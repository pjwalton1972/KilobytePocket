// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
package uk.kilobyte.pocket.link;

import android.annotation.SuppressLint;
import android.app.Presentation;
import android.app.Service;
import android.content.Context;
import android.content.Intent;
import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.PixelFormat;
import android.hardware.display.DisplayManager;
import android.hardware.display.VirtualDisplay;
import android.media.Image;
import android.media.ImageReader;
import android.net.LocalSocket;
import android.net.LocalSocketAddress;
import android.net.http.SslError;
import android.os.Binder;
import android.os.Handler;
import android.os.IBinder;
import android.os.Looper;
import android.util.Base64;
import android.util.Log;
import android.view.View;
import android.view.WindowManager;
import android.webkit.CookieManager;
import android.webkit.JsPromptResult;
import android.webkit.JsResult;
import android.webkit.RenderProcessGoneDetail;
import android.webkit.SslErrorHandler;
import android.webkit.WebChromeClient;
import android.webkit.WebResourceError;
import android.webkit.WebResourceRequest;
import android.webkit.WebResourceResponse;
import android.webkit.WebSettings;
import android.webkit.WebStorage;
import android.webkit.WebView;
import android.webkit.WebViewClient;
import android.widget.FrameLayout;
import androidx.webkit.ProxyConfig;
import androidx.webkit.ProxyController;
import androidx.webkit.WebViewCompat;
import androidx.webkit.WebViewFeature;
import java.io.BufferedReader;
import java.io.ByteArrayOutputStream;
import java.io.IOException;
import java.io.InputStreamReader;
import java.io.OutputStream;
import java.nio.charset.StandardCharsets;
import java.util.Collections;
import org.json.JSONException;
import org.json.JSONObject;

/**
 * Opens web pages for a Psion, where no one sees them. Everything that they load comes by way of Link's fence, which keeps them off the
 * network at home. Link asks for things, a line of JSON at a time (web/phone.go), and they're done on the main thread.
 */
public final class PagesService extends Service {
    private static final String TAG = "PocketLink";
    private static final int WIDE = 800, TALL = 1200;
    // Everything stays in the one page, and nothing goes round the fence.
    private static final String FIRST = "window.open = u => { if (u) location.href = u; return window; }; addEventListener('click', e => { const a = e.target.closest && e.target.closest('a[target],form[target]'); if (a) a.target = '_self'; }, true);"
        + " addEventListener('submit', e => { e.target.target = '_self'; }, true); for (const n of ['RTCPeerConnection', 'webkitRTCPeerConnection']) try { delete window[n]; } catch (e) { }";

    private final Handler main = new Handler(Looper.getMainLooper());
    private LocalSocket socket;
    private OutputStream out;
    private ImageReader reader;
    private VirtualDisplay display;
    private Presentation shown;
    private FrameLayout frame;
    private WebView page;
    private String usual;                            // what it says that it is
    private int going;                               // the question that's waiting for a page to open, or 0
    private Runnable soon;

    @Override public IBinder onBind(Intent i) {
        if (socket == null) {
            final String path = i.getStringExtra("socket");
            WebView.setDataDirectorySuffix("pages");
            new Thread(() -> listen(path), "pages").start();
        }
        return new Binder();
    }

    private void listen(String path) {
        try {
            socket = new LocalSocket();
            socket.connect(new LocalSocketAddress(path, LocalSocketAddress.Namespace.FILESYSTEM));
            out = socket.getOutputStream();
            out.write("web\n".getBytes(StandardCharsets.UTF_8));
            BufferedReader r = new BufferedReader(new InputStreamReader(socket.getInputStream(), StandardCharsets.UTF_8));
            for (String l; (l = r.readLine()) != null;) {
                final JSONObject m = new JSONObject(l);
                main.post(() -> {
                    try { asked(m, m.getInt("id")); } catch (Exception e) { Log.w(TAG, "The browser", e); say(m.optInt("id"), null, "it went wrong"); }
                });
            }
        } catch (IOException | JSONException e) { Log.w(TAG, "The browser's been left", e); }
    }

    private void write(JSONObject m) {
        final byte[] b = (m + "\n").getBytes(StandardCharsets.UTF_8);
        synchronized (this) { try { out.write(b); } catch (IOException e) { /* no one's listening */ } }
    }
    private void say(int id, Object value, String error) {
        try { write(new JSONObject().put("id", id).put("value", value == null ? JSONObject.NULL : value).put("error", error == null ? "" : error)); } catch (JSONException e) { throw new IllegalStateException(e); }
    }
    private void happened(String what) { try { write(new JSONObject().put("event", what)); } catch (JSONException e) { throw new IllegalStateException(e); } }

    private void asked(JSONObject m, int id) throws JSONException {
        switch (m.getString("do")) {
            case "open": open(m.getString("who"), m.getString("proxy"), id); return;
            case "close": close(); say(id, true, null); return;
            case "forget":
                if (m.getString("who").equals(last())) { close(); clear(() -> { remember(""); say(id, true, null); }); } else say(id, true, null);
                return;
            default: break;
        }
        if (page == null) { say(id, null, "there's no page"); return; }
        switch (m.getString("do")) {
            case "go": {
                String agent = m.optString("agent");
                page.getSettings().setUserAgentString(agent.isEmpty() ? usual : agent);
                gone("net::ERR_ABORTED");
                going = id;
                page.stopLoading();
                page.loadUrl(m.getString("url"));
                return;
            }
            // (What comes back is JSON already.)
            case "script": page.evaluateJavascript(m.getString("script"), v -> { try { say(id, v == null || v.equals("null") ? null : new org.json.JSONTokener(v).nextValue(), null); } catch (JSONException e) { say(id, null, "it isn't JSON"); } }); return;
            case "shot": shot((float) m.getDouble("x"), (float) m.getDouble("y"), (float) m.getDouble("w"), (float) m.getDouble("h"), (float) m.getDouble("scale"), id); return;
            default: say(id, null, "what?");
        }
    }

    /** The page has opened, or not: trouble is in Chromium's words, or empty. */
    private void gone(String trouble) {
        if (soon != null) main.removeCallbacks(soon);
        soon = null;
        if (going != 0) say(going, trouble, null);
        going = 0;
    }

    // ------------------------------------------------ one Psion's cookies

    private String last() { return getSharedPreferences("pages", Context.MODE_PRIVATE).getString("who", ""); }
    private void remember(String who) { getSharedPreferences("pages", Context.MODE_PRIVATE).edit().putString("who", who).commit(); }
    private void clear(Runnable then) {
        WebStorage.getInstance().deleteAllData();
        CookieManager.getInstance().removeAllCookies(b -> { CookieManager.getInstance().flush(); then.run(); });
    }

    private void open(String who, String proxy, int id) {
        if (!WebViewFeature.isFeatureSupported(WebViewFeature.PROXY_OVERRIDE) || !WebViewFeature.isFeatureSupported(WebViewFeature.DOCUMENT_START_SCRIPT)) { say(id, null, "it's too old"); return; }
        ProxyConfig c = new ProxyConfig.Builder().addProxyRule("http://" + proxy).removeImplicitRules().build();
        ProxyController.getInstance().setProxyOverride(c, main::post, () -> {
            Runnable begin = () -> { remember(who); make(); say(id, true, null); };
            if (page != null) close();
            if (who.equals(last())) CookieManager.getInstance().removeSessionCookies(b -> begin.run()); else clear(begin);
        });
    }

    // ------------------------------------------------ the page

    @SuppressLint("SetJavaScriptEnabled")
    private void make() {
        // A screen that's only ever drawn in memory: a page that isn't on one is half asleep.
        Context on = this;
        try {
            reader = ImageReader.newInstance(WIDE, TALL, PixelFormat.RGBA_8888, 2);
            reader.setOnImageAvailableListener(r -> { Image i = r.acquireLatestImage(); if (i != null) i.close(); }, main);
            display = ((DisplayManager) getSystemService(DISPLAY_SERVICE)).createVirtualDisplay("Pages", WIDE, TALL, 160, reader.getSurface(), DisplayManager.VIRTUAL_DISPLAY_FLAG_OWN_CONTENT_ONLY);
            shown = new Presentation(this, display.getDisplay(), android.R.style.Theme_Black_NoTitleBar_Fullscreen);
            shown.getWindow().addFlags(WindowManager.LayoutParams.FLAG_NOT_FOCUSABLE);          // or a box in a page could bring the phone's keyboard up
            on = shown.getContext();
        } catch (RuntimeException e) { Log.w(TAG, "There's no screen for pages", e); shown = null; }
        page = new WebView(on);
        frame = new FrameLayout(on);
        frame.setBackgroundColor(Color.WHITE);
        frame.addView(page, new FrameLayout.LayoutParams(WIDE, TALL));
        if (shown != null) {
            try { shown.setContentView(frame, new FrameLayout.LayoutParams(WIDE, TALL)); shown.show(); } catch (RuntimeException e) { Log.w(TAG, "Pages can't be on a screen", e); shown = null; }
        }
        if (shown == null) lay();
        page.setBackgroundColor(Color.WHITE);
        page.setVerticalScrollBarEnabled(false);
        page.setHorizontalScrollBarEnabled(false);
        page.setInitialScale((int) (100 * on.getResources().getDisplayMetrics().density));
        WebSettings s = page.getSettings();
        usual = s.getUserAgentString();
        s.setJavaScriptEnabled(true);
        s.setDomStorageEnabled(true);
        s.setAllowFileAccess(false);
        s.setAllowContentAccess(false);
        s.setGeolocationEnabled(false);
        s.setSupportZoom(false);
        s.setTextZoom(100);
        s.setUseWideViewPort(true);
        s.setMixedContentMode(WebSettings.MIXED_CONTENT_COMPATIBILITY_MODE);
        WebViewCompat.addDocumentStartJavaScript(page, FIRST, Collections.singleton("*"));
        page.setWebViewClient(new Client());
        page.setWebChromeClient(new WebChromeClient() {                                            // no one's there to answer
            @Override public boolean onJsAlert(WebView v, String u, String t, JsResult r) { r.confirm(); return true; }
            @Override public boolean onJsBeforeUnload(WebView v, String u, String t, JsResult r) { r.confirm(); return true; }
            @Override public boolean onJsConfirm(WebView v, String u, String t, JsResult r) { r.cancel(); return true; }
            @Override public boolean onJsPrompt(WebView v, String u, String t, String d, JsPromptResult r) { r.cancel(); return true; }
        });
        page.setDownloadListener((u, agent, disposition, type, size) -> {
            try {
                String k = CookieManager.getInstance().getCookie(u);
                write(new JSONObject().put("event", "download").put("url", u).put("agent", agent == null ? "" : agent).put("name", disposition == null ? "" : disposition).put("size", size).put("cookie", k == null ? "" : k));
            } catch (JSONException e) { throw new IllegalStateException(e); }
            gone("net::ERR_ABORTED");
        });
    }
    private void lay() {
        frame.measure(View.MeasureSpec.makeMeasureSpec(WIDE, View.MeasureSpec.EXACTLY), View.MeasureSpec.makeMeasureSpec(TALL, View.MeasureSpec.EXACTLY));
        frame.layout(0, 0, WIDE, TALL);
    }

    private void close() {
        gone("net::ERR_ABORTED");
        CookieManager.getInstance().flush();
        if (page != null) { frame.removeView(page); page.destroy(); }
        page = null;
        if (shown != null) shown.dismiss();
        shown = null;
        if (display != null) display.release();
        display = null;
        if (reader != null) reader.close();
        reader = null;
    }

    private final class Client extends WebViewClient {
        @Override public boolean shouldOverrideUrlLoading(WebView v, WebResourceRequest r) {
            String s = r.getUrl().getScheme();
            if ("http".equalsIgnoreCase(s) || "https".equalsIgnoreCase(s)) return false;
            if (r.isForMainFrame()) gone("net::ERR_BLOCKED_BY_CLIENT");
            return true;                             // it's for some app or other
        }
        // It's here before the page is, or before it turns out that there isn't one.
        @Override public void onPageStarted(WebView v, String u, Bitmap b) {
            happened("move");
            if (going == 0) return;
            if (soon != null) main.removeCallbacks(soon);
            soon = () -> gone("");
            main.postDelayed(soon, 300);
        }
        @Override public void onPageCommitVisible(WebView v, String u) { gone(""); }
        @Override public void onPageFinished(WebView v, String u) { happened("load"); if (going != 0 && soon != null) gone(""); }
        @Override public void onReceivedError(WebView v, WebResourceRequest r, WebResourceError e) { if (r.isForMainFrame()) gone(String.valueOf(e.getDescription())); }
        @Override public void onReceivedHttpError(WebView v, WebResourceRequest r, WebResourceResponse a) { if (r.isForMainFrame() && a.getStatusCode() == 502) gone("net::ERR_HTTP_RESPONSE_CODE_FAILURE"); }     // which may be the fence's
        @Override public void onReceivedSslError(WebView v, SslErrorHandler h, SslError e) { h.cancel(); if (going != 0 && soon == null) gone("net::ERR_CERT_INVALID"); }
        @Override public boolean onRenderProcessGone(WebView v, RenderProcessGoneDetail d) { Log.w(TAG, "A page fell over"); main.post(PagesService.this::leave); return true; }
    }

    private void shot(float x, float y, float w, float h, float scale, int id) {
        final Runnable draw = new Runnable() {
            private boolean done;
            @Override public void run() {
                if (done) return;
                done = true;
                if (page == null) { say(id, null, "there's no page"); return; }
                Bitmap b = Bitmap.createBitmap(Math.max(1, Math.min(1000, Math.round(w * scale))), Math.max(1, Math.min(1000, Math.round(h * scale))), Bitmap.Config.ARGB_8888);
                b.eraseColor(Color.WHITE);
                Canvas c = new Canvas(b);
                float each = page.getScale();        // dots to one of the page's own
                c.scale(scale / each, scale / each);
                c.translate(-x * each, -y * each);
                frame.draw(c);
                ByteArrayOutputStream o = new ByteArrayOutputStream();
                b.compress(Bitmap.CompressFormat.PNG, 100, o);
                say(id, Base64.encodeToString(o.toByteArray(), Base64.NO_WRAP), null);
            }
        };
        page.postVisualStateCallback(id, new WebView.VisualStateCallback() { @Override public void onComplete(long n) { draw.run(); } });
        main.postDelayed(draw, 700);
    }

    private void leave() { android.os.Process.killProcess(android.os.Process.myPid()); }

    @Override public void onDestroy() {
        if (page != null) close();
        super.onDestroy();
        main.post(this::leave);                      // so that nothing of it is left in the phone's memory
    }
}
