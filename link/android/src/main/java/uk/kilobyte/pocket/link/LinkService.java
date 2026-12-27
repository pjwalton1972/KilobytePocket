// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Pete Walton
package uk.kilobyte.pocket.link;

import android.app.Notification;
import android.app.NotificationChannel;
import android.app.NotificationManager;
import android.app.PendingIntent;
import android.app.Service;
import android.content.BroadcastReceiver;
import android.content.ComponentName;
import android.content.Context;
import android.content.Intent;
import android.content.IntentFilter;
import android.content.ServiceConnection;
import android.content.pm.ServiceInfo;
import android.hardware.usb.UsbDevice;
import android.hardware.usb.UsbDeviceConnection;
import android.hardware.usb.UsbManager;
import android.net.LocalSocket;
import android.net.LocalSocketAddress;
import android.os.Build;
import android.os.Environment;
import android.os.Handler;
import android.os.IBinder;
import android.os.Looper;
import android.os.PowerManager;
import android.util.Log;
import com.hoho.android.usbserial.driver.UsbSerialDriver;
import com.hoho.android.usbserial.driver.UsbSerialPort;
import com.hoho.android.usbserial.driver.UsbSerialProber;
import com.hoho.android.usbserial.util.SerialInputOutputManager;
import java.io.BufferedReader;
import java.io.File;
import java.io.IOException;
import java.io.InputStream;
import java.io.InputStreamReader;
import java.io.OutputStream;
import java.net.Inet4Address;
import java.net.InetAddress;
import java.net.NetworkInterface;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.Collections;
import java.util.List;
import org.json.JSONArray;
import org.json.JSONException;
import org.json.JSONObject;

/** Runs Link itself, which is the same program as a computer's, and gives it what Android won't: the USB adapter and a browser. */
public final class LinkService extends Service {
    private static final String TAG = "PocketLink", ALLOW = "uk.kilobyte.pocket.link.ALLOW", QUIT = "uk.kilobyte.pocket.link.QUIT";
    static String url;                               // the window's, once it's running

    private final Handler main = new Handler(Looper.getMainLooper());
    private Process link;
    private File socket;
    private OutputStream control;                    // only written to on the thread "say"
    private android.os.HandlerThread sayer;
    private Handler say;
    private String told = "";
    private UsbManager usb;
    private String refused = "";                     // the adapter that we've been told not to use
    private boolean asking, bound;
    private Cable cable;
    private PowerManager.WakeLock awake;

    @Override public IBinder onBind(Intent i) { return null; }

    @Override public void onCreate() {
        super.onCreate();
        usb = (UsbManager) getSystemService(USB_SERVICE);
        awake = ((PowerManager) getSystemService(POWER_SERVICE)).newWakeLock(PowerManager.PARTIAL_WAKE_LOCK, "PocketLink:cable");
        awake.setReferenceCounted(false);
        NotificationManager n = (NotificationManager) getSystemService(NOTIFICATION_SERVICE);
        NotificationChannel c = new NotificationChannel("running", "While it's running", NotificationManager.IMPORTANCE_LOW);
        c.setShowBadge(false);
        n.createNotificationChannel(c);
        PendingIntent open = PendingIntent.getActivity(this, 0, new Intent(this, LinkActivity.class), PendingIntent.FLAG_IMMUTABLE);
        PendingIntent quit = PendingIntent.getService(this, 1, new Intent(this, LinkService.class).setAction(QUIT), PendingIntent.FLAG_IMMUTABLE);
        Notification b = new Notification.Builder(this, "running").setSmallIcon(R.drawable.ic_running).setContentTitle("Kilobyte Pocket Link is running").setContentText("Psions can connect to this phone")
            .setContentIntent(open).setOngoing(true).addAction(new Notification.Action.Builder(null, "Quit", quit).build()).build();
        if (Build.VERSION.SDK_INT >= 29) startForeground(1, b, ServiceInfo.FOREGROUND_SERVICE_TYPE_CONNECTED_DEVICE); else startForeground(1, b);
        IntentFilter f = new IntentFilter(ALLOW);
        f.addAction(UsbManager.ACTION_USB_DEVICE_ATTACHED);
        f.addAction(UsbManager.ACTION_USB_DEVICE_DETACHED);
        if (Build.VERSION.SDK_INT >= 33) registerReceiver(happened, f, RECEIVER_NOT_EXPORTED); else registerReceiver(happened, f);
        sayer = new android.os.HandlerThread("say");
        sayer.start();
        say = new Handler(sayer.getLooper());
        start();
    }

    @Override public int onStartCommand(Intent i, int flags, int id) {
        if (i != null && QUIT.equals(i.getAction())) quit();
        return START_NOT_STICKY;
    }

    private void quit() { try { link.getOutputStream().close(); } catch (Exception e) { stopSelf(); } }       // it goes when that does

    private void start() {
        socket = new File(getCacheDir(), "s");
        File saves = new File(Environment.getExternalStoragePublicDirectory(Environment.DIRECTORY_DOWNLOADS), "Kilobyte Pocket");
        if (!saves.isDirectory() && !saves.mkdirs()) { File d = getExternalFilesDir(null); saves = new File(d != null ? d : getFilesDir(), "From the Psion"); }
        String name = android.provider.Settings.Global.getString(getContentResolver(), "device_name");
        if (name == null || name.isEmpty()) name = Build.MODEL;
        ProcessBuilder b = new ProcessBuilder(getApplicationInfo().nativeLibraryDir + "/libpocketlink.so", "-phone", socket.getPath(), "-data", new File(getFilesDir(), "link").getPath(), "-saves", saves.getPath(), "-name", name);
        b.environment().put("HOME", getFilesDir().getPath());
        b.environment().put("TMPDIR", getCacheDir().getPath());
        try { link = b.start(); } catch (IOException e) { Log.e(TAG, "It won't start", e); stopSelf(); return; }
        final Process p = link;
        new Thread(() -> { try (BufferedReader r = new BufferedReader(new InputStreamReader(p.getErrorStream()))) { for (String l; (l = r.readLine()) != null;) Log.w(TAG, l); } catch (IOException e) { /* it's gone */ } }, "trouble").start();
        new Thread(() -> {
            try (BufferedReader r = new BufferedReader(new InputStreamReader(p.getInputStream()))) {
                String u = r.readLine();
                if (u != null) main.post(() -> { url = u; if (LinkActivity.now != null) LinkActivity.now.show(u); });
                while (r.readLine() != null) { /* there's no more */ }
            } catch (IOException e) { /* it's gone */ }
            main.post(() -> { if (link == p) { link = null; stopSelf(); } });
        }, "link").start();
        new Thread(this::talk, "talk").start();
    }

    private LocalSocket call(String what) throws IOException {
        LocalSocket s = new LocalSocket();
        s.connect(new LocalSocketAddress(socket.getPath(), LocalSocketAddress.Namespace.FILESYSTEM));
        s.getOutputStream().write((what + "\n").getBytes(StandardCharsets.UTF_8));
        return s;
    }

    private void talk() {
        for (int i = 0; i < 100; i++) {
            try (LocalSocket s = call("phone")) {
                final OutputStream o = s.getOutputStream();
                say.post(() -> { control = o; told = ""; });
                say.post(look);
                BufferedReader r = new BufferedReader(new InputStreamReader(s.getInputStream(), StandardCharsets.UTF_8));
                for (String l; (l = r.readLine()) != null;) {
                    JSONObject m = new JSONObject(l);
                    String what = m.optString("do");
                    boolean on = m.optBoolean("on");
                    main.post(() -> {
                        switch (what) {
                            case "serial": serial(); break;
                            case "web": if (on) browser(); else noBrowser(); break;
                            case "speed": if (cable != null) cable.speed(m.optInt("baud", 115200)); break;
                            case "reveal": if (LinkActivity.now != null) LinkActivity.now.downloads(); break;
                            default: break;
                        }
                    });
                }
                return;
            } catch (IOException | JSONException e) {
                if (link == null) return;
                try { Thread.sleep(100); } catch (InterruptedException x) { return; }          // it isn't up yet
            }
        }
    }

    private void tell(JSONObject m) {
        say.post(() -> { try { if (control != null) control.write((m + "\n").getBytes(StandardCharsets.UTF_8)); } catch (IOException e) { control = null; } });
    }

    // ------------------------------------------------ the network

    /** Tells it which addresses there are and what's plugged in, whenever that's changed. */
    private final Runnable look = new Runnable() {
        @Override public void run() {
            say.removeCallbacks(this);
            say.postDelayed(this, 5000);
            try {
                UsbSerialDriver d = adapter();
                JSONObject m = new JSONObject().put("usb", d == null ? "" : called(d.getDevice())).put("addresses", new JSONArray(addresses()));
                String s = m + "\n";
                if (control == null || s.equals(told)) return;
                control.write(s.getBytes(StandardCharsets.UTF_8));
                told = s;
            } catch (IOException | JSONException e) { control = null; }
        }
    };

    /** WiFi's and the phone's own hotspot's: not the mobile network's, where no Psion could reach it. */
    private static List<String> addresses() {
        List<String> l = new ArrayList<>();
        try {
            for (NetworkInterface n : Collections.list(NetworkInterface.getNetworkInterfaces())) {
                String s = n.getName();
                if (!n.isUp() || n.isLoopback() || n.isPointToPoint() || s.startsWith("rmnet") || s.startsWith("ccmni") || s.startsWith("dummy") || s.startsWith("v4-")) continue;
                for (InetAddress a : Collections.list(n.getInetAddresses())) if (a instanceof Inet4Address && !a.isLinkLocalAddress()) { if (s.startsWith("wlan")) l.add(0, a.getHostAddress()); else l.add(a.getHostAddress()); }
            }
        } catch (IOException e) { /* there are none, then */ }
        return l;
    }

    // ------------------------------------------------ the cable

    private UsbSerialDriver adapter() {
        List<UsbSerialDriver> l = UsbSerialProber.getDefaultProber().findAllDrivers(usb);
        return l.isEmpty() ? null : l.get(0);
    }
    private static String called(UsbDevice d) { String s = d.getProductName(); return s == null || s.isEmpty() ? "USB adapter" : s; }

    private final BroadcastReceiver happened = new BroadcastReceiver() {
        @Override public void onReceive(Context c, Intent i) {
            if (ALLOW.equals(i.getAction())) {
                asking = false;
                UsbSerialDriver d = adapter();
                if (d == null) return;
                if (usb.hasPermission(d.getDevice())) serial(); else { refused = d.getDevice().getDeviceName(); no("This app wasn't allowed to use the adapter. Unplug it, plug it in again and choose OK"); }
                return;
            }
            refused = ""; asking = false;
            say.post(look);
        }
    };

    private void no(String why) { try { tell(new JSONObject().put("serial", why)); } catch (JSONException e) { throw new IllegalStateException(e); } }

    private void serial() {
        UsbSerialDriver d = adapter();
        if (d == null) { no("It isn't plugged in"); return; }
        UsbDevice v = d.getDevice();
        if (!usb.hasPermission(v)) {
            if (v.getDeviceName().equals(refused)) { no("This app wasn't allowed to use the adapter. Unplug it, plug it in again and choose OK"); return; }
            if (asking) return;
            asking = true;
            int f = Build.VERSION.SDK_INT >= 31 ? PendingIntent.FLAG_MUTABLE : 0;            // Android puts the answer in it
            usb.requestPermission(v, PendingIntent.getBroadcast(this, 2, new Intent(ALLOW).setPackage(getPackageName()), f));
            return;
        }
        if (cable != null) cable.end();
        try {
            cable = new Cable(d);
        } catch (IOException | RuntimeException e) { Log.w(TAG, "The adapter", e); cable = null; no("The adapter won't open. Try unplugging it"); }
    }

    /** What's on the cable goes to Link, and the other way. */
    private final class Cable implements SerialInputOutputManager.Listener {
        private final UsbSerialPort port;
        private final SerialInputOutputManager io;
        private final LocalSocket s;
        private boolean over, ready;
        private final Runnable lines = new Runnable() {                                // whether the other end is still there, if the cable tells us
            @Override public void run() {
                synchronized (Cable.this) { if (over) return; }
                try {
                    boolean now = port.getDSR() || port.getCD();
                    if (now != ready) { ready = now; tell(new JSONObject().put("away", !now)); }
                    say.postDelayed(this, 300);
                } catch (IOException | RuntimeException | JSONException e) { /* it can't */ }
            }
        };

        Cable(UsbSerialDriver d) throws IOException {
            UsbDeviceConnection c = usb.openDevice(d.getDevice());
            if (c == null) throw new IOException("no connection");
            port = d.getPorts().get(0);
            LocalSocket l = null;
            try {
                port.open(c);
                port.setParameters(115200, 8, UsbSerialPort.STOPBITS_1, UsbSerialPort.PARITY_NONE);
                try { port.setDTR(true); port.setRTS(true); } catch (UnsupportedOperationException e) { /* it has none */ }
                l = call("serial");
            } catch (IOException | RuntimeException e) {
                try { port.close(); } catch (IOException x) { c.close(); }
                throw e;
            }
            s = l;
            awake.acquire();
            io = new SerialInputOutputManager(port, this);
            io.start();
            try { tell(new JSONObject().put("away", false)); } catch (JSONException e) { throw new IllegalStateException(e); }
            say.post(lines);
            new Thread(() -> {
                byte[] b = new byte[4096];
                try {
                    InputStream i = s.getInputStream();
                    for (int n; (n = i.read(b)) > 0;) port.write(b, n, 5000);
                } catch (IOException | RuntimeException e) { /* one end's gone */ }
                end();
            }, "to the cable").start();
        }
        void speed(int baud) { try { port.setParameters(baud, 8, UsbSerialPort.STOPBITS_1, UsbSerialPort.PARITY_NONE); } catch (IOException | RuntimeException e) { Log.w(TAG, "The adapter's speed", e); } }
        @Override public void onNewData(byte[] b) { try { s.getOutputStream().write(b); } catch (IOException e) { end(); } }
        @Override public void onRunError(Exception e) { end(); }
        synchronized void end() {
            if (over) return;
            over = true;
            io.stop();
            try { s.shutdownInput(); } catch (IOException e) { /* it was */ }
            try { s.close(); } catch (IOException e) { /* it was */ }
            try { port.close(); } catch (IOException e) { /* it's been pulled out */ }
            main.post(() -> { if (cable == this) { cable = null; if (!bound) awake.release(); } });
        }
    }

    // ------------------------------------------------ the browser

    private final ServiceConnection pages = new ServiceConnection() {
        @Override public void onServiceConnected(ComponentName n, IBinder b) { }
        @Override public void onServiceDisconnected(ComponentName n) { noBrowser(); }                 // it fell over: Link will ask again if it's wanted
    };
    private void browser() {
        noBrowser();
        bound = bindService(new Intent(this, PagesService.class).putExtra("socket", socket.getPath()), pages, BIND_AUTO_CREATE | BIND_IMPORTANT);
        if (bound) awake.acquire();
    }
    private void noBrowser() {
        if (bound) unbindService(pages);
        bound = false;
        if (cable == null) awake.release();
    }

    @Override public void onDestroy() {
        unregisterReceiver(happened);
        noBrowser();
        if (cable != null) cable.end();
        awake.release();
        sayer.quit();
        if (link != null) { Process p = link; link = null; quietly(p); }
        url = null;
        if (LinkActivity.now != null) LinkActivity.now.finishAndRemoveTask();
        super.onDestroy();
    }
    private static void quietly(Process p) { try { p.getOutputStream().close(); } catch (IOException e) { p.destroy(); } }
}
