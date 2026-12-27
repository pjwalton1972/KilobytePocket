// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
package uk.kilobyte.pocket.link;

import android.Manifest;
import android.annotation.SuppressLint;
import android.app.Activity;
import android.app.DownloadManager;
import android.content.ClipData;
import android.content.Intent;
import android.content.pm.PackageManager;
import android.graphics.Color;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.view.View;
import android.view.WindowInsets;
import android.webkit.ValueCallback;
import android.webkit.WebChromeClient;
import android.webkit.WebResourceRequest;
import android.webkit.WebSettings;
import android.webkit.WebView;
import android.webkit.WebViewClient;
import android.widget.FrameLayout;

/** The window: Link's own page, which only this app can open. LinkService does the work, and carries on without it. */
public final class LinkActivity extends Activity {
    private static final int FILES = 1;
    static LinkActivity now;
    private FrameLayout frame;
    private WebView page;
    private ValueCallback<Uri[]> choosing;
    private String showing = "";

    @Override protected void onCreate(Bundle state) {
        super.onCreate(state);
        now = this;
        frame = new FrameLayout(this);
        colour();
        // Clear of the clock, the camera and the keyboard.
        frame.setOnApplyWindowInsetsListener((v, i) -> {
            if (Build.VERSION.SDK_INT >= 30) {
                android.graphics.Insets s = i.getInsets(WindowInsets.Type.systemBars() | WindowInsets.Type.displayCutout() | WindowInsets.Type.ime());
                v.setPadding(s.left, s.top, s.right, s.bottom);
                return WindowInsets.CONSUMED;
            }
            v.setPadding(i.getSystemWindowInsetLeft(), i.getSystemWindowInsetTop(), i.getSystemWindowInsetRight(), i.getSystemWindowInsetBottom());
            return i.consumeSystemWindowInsets();
        });
        setContentView(frame);
        String want = Build.VERSION.SDK_INT >= 33 ? Manifest.permission.POST_NOTIFICATIONS : Build.VERSION.SDK_INT <= 29 ? Manifest.permission.WRITE_EXTERNAL_STORAGE : null;
        if (want != null && checkSelfPermission(want) != PackageManager.PERMISSION_GRANTED) requestPermissions(new String[]{want}, 1);
        begin();
    }

    @Override protected void onNewIntent(Intent i) { super.onNewIntent(i); begin(); }

    private void begin() {
        startForegroundService(new Intent(this, LinkService.class));
        show(LinkService.url);
    }

    private boolean dark() { return (getResources().getConfiguration().uiMode & android.content.res.Configuration.UI_MODE_NIGHT_MASK) == android.content.res.Configuration.UI_MODE_NIGHT_YES; }
    private void colour() {
        boolean d = dark();
        frame.setBackgroundColor(Color.parseColor(d ? "#1f2923" : "#f8faf4"));
        getWindow().getDecorView().setSystemUiVisibility(d ? 0 : View.SYSTEM_UI_FLAG_LIGHT_STATUS_BAR | View.SYSTEM_UI_FLAG_LIGHT_NAVIGATION_BAR);
    }
    @Override public void onConfigurationChanged(android.content.res.Configuration c) { super.onConfigurationChanged(c); colour(); }

    /** From the service, once it's ready: or null when it's finished. */
    @SuppressLint("SetJavaScriptEnabled")
    void show(String url) {
        if (url == null || url.equals(showing)) return;
        showing = url;
        if (page != null) { frame.removeView(page); page.destroy(); }
        page = new WebView(this);
        page.setBackgroundColor(Color.TRANSPARENT);
        WebSettings s = page.getSettings();
        s.setJavaScriptEnabled(true);
        s.setAllowFileAccess(false);
        s.setAllowContentAccess(true);               // for the files that are chosen
        s.setCacheMode(WebSettings.LOAD_NO_CACHE);
        final String host = Uri.parse(url).getAuthority();
        page.setWebViewClient(new WebViewClient() {
            @Override public boolean shouldOverrideUrlLoading(WebView v, WebResourceRequest r) {
                if (host.equals(r.getUrl().getAuthority())) return false;
                try { startActivity(new Intent(Intent.ACTION_VIEW, r.getUrl())); } catch (Exception e) { /* there's nothing to open it with */ }
                return true;
            }
        });
        page.setWebChromeClient(new WebChromeClient() {
            @Override public boolean onShowFileChooser(WebView v, ValueCallback<Uri[]> done, FileChooserParams p) {
                if (choosing != null) choosing.onReceiveValue(null);
                choosing = done;
                Intent i = new Intent(Intent.ACTION_OPEN_DOCUMENT).addCategory(Intent.CATEGORY_OPENABLE).setType("*/*").putExtra(Intent.EXTRA_ALLOW_MULTIPLE, true);
                try { startActivityForResult(i, FILES); } catch (Exception e) { choosing = null; done.onReceiveValue(null); }
                return true;
            }
        });
        frame.addView(page, new FrameLayout.LayoutParams(-1, -1));
        page.loadUrl(url);
    }

    @Override protected void onActivityResult(int request, int result, Intent data) {
        if (request != FILES || choosing == null) return;
        Uri[] l = null;
        if (result == RESULT_OK && data != null) {
            ClipData c = data.getClipData();
            if (c != null) { l = new Uri[c.getItemCount()]; for (int i = 0; i < l.length; i++) l[i] = c.getItemAt(i).getUri(); }
            else if (data.getData() != null) l = new Uri[]{data.getData()};
        }
        choosing.onReceiveValue(l);
        choosing = null;
    }

    void downloads() { try { startActivity(new Intent(DownloadManager.ACTION_VIEW_DOWNLOADS)); } catch (Exception e) { /* it's in Downloads all the same */ } }

    @Override public void onBackPressed() { if (page != null && page.canGoBack()) page.goBack(); else moveTaskToBack(true); }
    @Override protected void onDestroy() { if (now == this) now = null; if (page != null) page.destroy(); super.onDestroy(); }
}
