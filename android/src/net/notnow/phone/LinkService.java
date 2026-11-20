package net.notnow.phone;

import android.app.Notification;
import android.app.NotificationChannel;
import android.app.NotificationManager;
import android.app.PendingIntent;
import android.app.Service;
import android.content.ClipData;
import android.content.ClipboardManager;
import android.content.Context;
import android.content.Intent;
import android.content.IntentFilter;
import android.database.Cursor;
import android.net.Uri;
import android.os.BatteryManager;
import android.os.Build;
import android.os.Handler;
import android.os.IBinder;
import android.os.Looper;
import android.provider.OpenableColumns;
import java.io.IOException;
import java.io.InputStream;
import java.util.ArrayList;
import java.util.Collections;
import java.util.List;
import java.util.concurrent.CountDownLatch;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;

/**
 * Keeps the link to the paired PC alive (a foreground service, so Android lets it run with the screen off): finds the PC again when its
 * address changes, reconnects, shows what the link does in one quiet notification, and is the one place everything else sends through.
 */
public final class LinkService extends Service {
    enum Status { IDLE, SEARCHING, CONNECTING, CONNECTED, PAIRING }

    static volatile Status status = Status.IDLE;
    static volatile String pcName = "", pairNumber = "", problem = "", transfer = "";
    static volatile List<String> apps = Collections.emptyList();
    static volatile int appsVersion = 0;
    /** What the PC said about itself (the status card of the Remote page); null until the first answer. */
    static final class PcStatus {
        int battery = -1, cpu = -1, memory = -1, gpu = -1, media = 0;
        boolean charging;
        String app = "", title = "", artist = "";
        long at;
    }
    static volatile PcStatus pcStatus;
    static void requestStatus() { send(Link.STATUS_REQUEST); }
    static volatile int iconsVersion = 0; // grows when an icon of a program arrives
    private static volatile java.io.File iconDir;
    /** The saved icon of a program of the list (a PNG), or null. */
    static java.io.File iconFile(String name) {
        java.io.File d = iconDir;
        return d == null ? null : new java.io.File(d, Integer.toHexString(name.hashCode()) + "_" + name.length() + ".png");
    }
    static volatile String lastClipboard = "";
    static final List<String> recent = new java.util.concurrent.CopyOnWriteArrayList<String>(); // the last files: "✓ name" / "✗ name"
    private static void remember(String line) {
        recent.add(0, line);
        while (recent.size() > 5) recent.remove(5);
    }
    static volatile boolean answered = false; // the user pressed "same" on the phone, the PC's answer is awaited
    private static LinkService current;

    private Prefs prefs;
    private final Handler main = new Handler(Looper.getMainLooper());
    private volatile Link link;
    private Thread runner;
    private volatile boolean running;
    private volatile String pairHost;
    private volatile int pairPort;
    private volatile boolean pairRequested;
    private final ExecutorService files = Executors.newSingleThreadExecutor();
    // Android forbids network calls on the screen thread (NetworkOnMainThreadException): every send from a button, the touchpad or a
    // notification goes through this one thread, in order.
    private final ExecutorService sender = Executors.newSingleThreadExecutor();
    private volatile int fileAnswer = -1;

    // ---- what the rest of the app calls ----
    static void start(Context c) {
        iconFolder(c);
        Intent i = new Intent(c, LinkService.class);
        if (Build.VERSION.SDK_INT >= 26) c.startForegroundService(i); else c.startService(i);
    }
    static void iconFolder(Context c) {
        java.io.File d = new java.io.File(c.getFilesDir(), "icons");
        d.mkdirs();
        iconDir = d;
    }
    static boolean connected() { return status == Status.CONNECTED && current != null && current.link != null; }
    /** Queues a message (safe from any thread, also the screen thread). False when there is no connection. */
    static boolean send(final int type, final byte[] payload) {
        LinkService s = current;
        final Link l = s == null ? null : s.link;
        if (l == null || status != Status.CONNECTED) return false;
        try {
            s.sender.execute(new Runnable() {
                public void run() {
                    try {
                        l.send(type, payload);
                    } catch (Exception e) {
                        l.close(); // the loop reconnects
                    }
                }
            });
        } catch (Exception e) {
            return false;
        }
        return true;
    }
    /** Sends now and waits (for a background thread only): a file goes piece by piece so it is never all in the queue. */
    private static boolean sendNow(int type, byte[] payload) {
        LinkService s = current;
        Link l = s == null ? null : s.link;
        if (l == null || status != Status.CONNECTED) return false;
        try {
            l.send(type, payload);
            return true;
        } catch (Exception e) {
            return false;
        }
    }
    static boolean send(int type) { return send(type, new byte[0]); }
    static void pairWith(String host, int port) {
        LinkService s = current;
        if (s == null) return;
        problem = "";
        answered = false;
        Diag.add("pairing with " + host + ":" + port);
        s.pairHost = host;
        s.pairPort = port;
        s.pairRequested = true;
        if (s.link != null) s.link.close();
    }
    static void answerPairing(final boolean same) {
        final LinkService s = current;
        final Link l = s == null ? null : s.link;
        if (l != null) s.sender.execute(new Runnable() { public void run() { l.confirmPairing(same); } });
        if (same) answered = true;
        else pairNumber = "";
    }
    static void forget() {
        LinkService s = current;
        if (s == null) return;
        s.prefs.forget();
        if (s.link != null) s.link.close();
        status = Status.IDLE;
        pcName = "";
    }
    static void sendClipboardText(String text) {
        if (text == null || text.isEmpty() || text.length() > 1000000) return;
        lastClipboard = text;
        send(Link.CLIP_TEXT, new Link.Writer().str(text).toBytes());
    }
    static void sendFiles(final Context c, final List<Uri> uris) {
        final LinkService s = current;
        if (s == null) return;
        for (final Uri uri : uris) s.files.execute(new Runnable() { public void run() { s.sendOne(c.getApplicationContext(), uri); } });
    }
    static void requestApps() { send(Link.APPS_REQUEST); }

    // ---- the service ----
    @Override public IBinder onBind(Intent intent) { return null; }

    @Override public void onCreate() {
        super.onCreate();
        current = this;
        Link.logger = new Link.Logger() { public void log(String line) { Diag.add(line); } };
        Diag.add("service started");
        prefs = new Prefs(this);
        running = true;
        runner = new Thread(new Runnable() { public void run() { loop(); } }, "notnow-runner");
        runner.setDaemon(true);
        runner.start();
    }

    @Override public int onStartCommand(Intent intent, int flags, int startId) {
        showForeground();
        return START_STICKY;
    }

    @Override public void onDestroy() {
        running = false;
        if (link != null) link.close();
        files.shutdownNow();
        sender.shutdownNow();
        if (current == this) current = null;
        status = Status.IDLE;
        super.onDestroy();
    }

    private void showForeground() {
        NotificationManager nm = (NotificationManager) getSystemService(NOTIFICATION_SERVICE);
        if (Build.VERSION.SDK_INT >= 26) {
            NotificationChannel ch = new NotificationChannel("link", S.t("Link with the computer", "Связь с компьютером"), NotificationManager.IMPORTANCE_MIN);
            ch.setShowBadge(false);
            nm.createNotificationChannel(ch);
        }
        String text;
        switch (status) {
            case CONNECTED: text = S.t("Connected to ", "Подключено к ") + pcName; break;
            case PAIRING: text = S.t("Pairing…", "Подключение…"); break;
            case IDLE: text = prefs.paired() ? S.t("Waiting", "Ожидание") : S.t("No computer paired", "Компьютер не подключён"); break;
            default: text = S.t("Looking for ", "Поиск ") + prefs.pcName();
        }
        PendingIntent open = PendingIntent.getActivity(this, 0, new Intent(this, MainActivity.class), PendingIntent.FLAG_IMMUTABLE | PendingIntent.FLAG_UPDATE_CURRENT);
        Notification.Builder b = Build.VERSION.SDK_INT >= 26 ? new Notification.Builder(this, "link") : new Notification.Builder(this);
        b.setContentTitle("NotNow").setContentText(text).setSmallIcon(R.drawable.ic_stat).setContentIntent(open).setOngoing(true);
        Notification n = b.build();
        if (Build.VERSION.SDK_INT >= 29) startForeground(1, n, android.content.pm.ServiceInfo.FOREGROUND_SERVICE_TYPE_CONNECTED_DEVICE);
        else startForeground(1, n);
    }
    private void refreshNotification() {
        main.post(new Runnable() { public void run() { if (running) showForeground(); } });
    }

    // ---- the connection loop ----
    private void loop() {
        long backoff = 2000;
        while (running) {
            try {
                if (pairRequested) {
                    pairRequested = false;
                    pair();
                    continue;
                }
                if (!prefs.paired()) {
                    status = Status.IDLE;
                    refreshNotification();
                    Thread.sleep(500);
                    continue;
                }
                status = Status.CONNECTING;
                Link l = null;
                try {
                    l = Link.open(prefs.host(), prefs.port(), prefs.identity(), prefs.secret(), 4000);
                } catch (Exception e) {
                    l = null;
                }
                if (l == null) {
                    status = Status.SEARCHING;
                    refreshNotification();
                    for (String[] f : Link.discover(2500)) {
                        if (!prefs.pcName().isEmpty() && !f[2].equals(prefs.pcName())) continue;
                        try {
                            l = Link.open(f[0], Integer.parseInt(f[1]), prefs.identity(), prefs.secret(), 4000);
                            prefs.saveHost(f[0], Integer.parseInt(f[1]));
                            break;
                        } catch (Exception ignored) {
                        }
                    }
                }
                if (l == null) {
                    Thread.sleep(backoff);
                    backoff = Math.min(backoff * 2, 30000);
                    continue;
                }
                backoff = 2000;
                session(l, false);
            } catch (InterruptedException e) {
                return;
            } catch (Throwable t) {
                problem = String.valueOf(t.getMessage());
                try { Thread.sleep(3000); } catch (InterruptedException e) { return; }
            }
        }
    }

    private void pair() {
        Link l = null;
        try {
            l = Link.open(pairHost, pairPort, prefs.identity(), null, 5000);
        } catch (Exception e) {
            problem = e.getMessage() == null ? S.t("Cannot connect", "Не удалось подключиться") : e.getMessage();
            Diag.add("cannot connect: " + e);
            status = Status.IDLE;
            return;
        }
        final Link opened = l;
        final String host = pairHost;
        final int port = pairPort;
        session(opened, true, host, port);
    }

    private void session(Link l, boolean pairing) { session(l, pairing, prefs.host(), prefs.port()); }

    /** Runs one connection until it ends. */
    private void session(final Link l, final boolean pairing, final String host, final int port) {
        link = l;
        final CountDownLatch done = new CountDownLatch(1);
        if (pairing) { status = Status.PAIRING; pairNumber = ""; }
        l.start(new Link.Listener() {
            public void onPairNumber(String number) { pairNumber = number; }
            public void onReady() {
                if (pairing) prefs.savePairing(host, port, l.pcName, l.secret);
                pcName = l.pcName;
                pairNumber = "";
                answered = false;
                status = Status.CONNECTED;
                Diag.add("connected to " + l.pcName);
                refreshNotification();
                sendInfo();
                send(Link.COMPUTER_REQUEST); // which network cards can switch the computer on: kept for the "Turn on" button
                main.removeCallbacks(infoTick);
                main.postDelayed(infoTick, 60000);
            }
            public void onMessage(int type, Link.Reader r) { handle(type, r); }
            public void onClosed(String reason) {
                Diag.add("closed: " + reason);
                if (pairing && status == Status.PAIRING) problem = reason;
                done.countDown();
            }
        });
        try { done.await(); } catch (InterruptedException e) { l.close(); }
        link = null;
        pairNumber = "";
        if (status != Status.IDLE || prefs.paired()) status = prefs.paired() ? Status.SEARCHING : Status.IDLE;
        refreshNotification();
    }

    // The charge goes to the PC again every minute while connected (it was sent once, at connect, and went stale).
    private final Runnable infoTick = new Runnable() {
        public void run() {
            if (status != Status.CONNECTED || link == null) return;
            sendInfo();
            main.postDelayed(this, 60000);
        }
    };

    private void sendInfo() {
        Intent b = registerReceiver(null, new IntentFilter(Intent.ACTION_BATTERY_CHANGED));
        int level = -1, charging = 0;
        if (b != null) {
            int l = b.getIntExtra(BatteryManager.EXTRA_LEVEL, -1), scale = b.getIntExtra(BatteryManager.EXTRA_SCALE, 100);
            level = l < 0 ? -1 : l * 100 / Math.max(scale, 1);
            int st = b.getIntExtra(BatteryManager.EXTRA_STATUS, -1);
            charging = st == BatteryManager.BATTERY_STATUS_CHARGING || st == BatteryManager.BATTERY_STATUS_FULL ? 1 : 0;
        }
        send(Link.INFO, new Link.Writer().str(prefs.identity().name).i32(level).u8(charging).toBytes());
    }

    private void handle(int type, Link.Reader r) {
        switch (type) {
            case Link.CLIP_TEXT: {
                final String text = r.str(4 << 20);
                if (!r.ok() || !prefs.shareClipboard() || text.isEmpty()) return;
                lastClipboard = text;
                main.post(new Runnable() {
                    public void run() {
                        ClipboardManager cm = (ClipboardManager) getSystemService(CLIPBOARD_SERVICE);
                        if (cm != null) cm.setPrimaryClip(ClipData.newPlainText("NotNow", text));
                    }
                });
                break;
            }
            case Link.STATUS: {
                PcStatus s = new PcStatus();
                s.battery = r.i32();
                s.charging = r.u8() != 0;
                s.cpu = r.i32();
                s.memory = r.i32();
                s.gpu = r.i32();
                s.media = r.u8();
                s.app = r.str(200);
                s.title = r.str(600);
                s.artist = r.str(600);
                s.at = System.currentTimeMillis();
                if (r.ok()) pcStatus = s;
                break;
            }
            case Link.COMPUTER: {
                long n = r.u32();
                List<byte[]> macs = new ArrayList<byte[]>();
                for (long i = 0; i < n && i < 3 && r.ok(); ++i) macs.add(r.raw(6));
                if (r.ok() && !macs.isEmpty()) prefs.saveWakeAddresses(macs);
                break;
            }
            case Link.APPS: {
                long n = r.u32();
                List<String> list = new ArrayList<String>();
                for (long i = 0; i < n && i < 200 && r.ok(); ++i) list.add(r.str(400));
                apps = list;
                appsVersion++;
                for (String name : list) { // the icons the phone has not got yet
                    java.io.File f = iconFile(name);
                    if (f != null && !f.exists()) send(Link.APP_ICON_REQUEST, new Link.Writer().str(name).toBytes());
                }
                break;
            }
            case Link.APP_ICON: {
                String name = r.str(400);
                byte[] png = r.bytes(70000);
                java.io.File f = iconFile(name);
                if (r.ok() && f != null && png.length > 0) {
                    try {
                        java.io.FileOutputStream o = new java.io.FileOutputStream(f);
                        o.write(png);
                        o.close();
                        iconsVersion++;
                    } catch (java.io.IOException ignored) {
                    }
                }
                break;
            }
            case Link.FILE_END:
                fileAnswer = r.u8();
                break;
            case Link.PC_FILE_BEGIN: { // a file from the computer
                closeIncoming(false);
                String name = r.str(400).replaceAll("[\\\\/:*?\"<>|\\p{Cntrl}]", "_");
                long size = r.u64();
                if (!r.ok() || name.isEmpty()) break;
                openIncoming(name, size);
                break;
            }
            case Link.PC_FILE_DATA: {
                byte[] part = r.bytes(1 << 20);
                if (incoming != null && r.ok()) {
                    try {
                        incoming.write(part);
                        incomingGot += part.length;
                        transfer = "↓ " + incomingName + " " + (incomingSize > 0 ? Math.min(99, (int) (incomingGot * 100 / incomingSize)) : 0) + "%";
                    } catch (java.io.IOException e) {
                        closeIncoming(false);
                    }
                }
                break;
            }
            case Link.PC_FILE_END:
                closeIncoming(r.u8() == 1);
                break;
            default:
                break;
        }
    }

    // ---- files from the computer: saved in Downloads/NotNow, announced by a notification ----
    private java.io.OutputStream incoming;
    private android.net.Uri incomingUri;
    private java.io.File incomingFile;
    private String incomingName = "";
    private long incomingSize, incomingGot;
    private void openIncoming(String name, long size) {
        incomingName = name;
        incomingSize = size;
        incomingGot = 0;
        try {
            if (Build.VERSION.SDK_INT >= 29) {
                android.content.ContentValues v = new android.content.ContentValues();
                v.put(android.provider.MediaStore.MediaColumns.DISPLAY_NAME, name);
                String ext = android.webkit.MimeTypeMap.getFileExtensionFromUrl(name.replace(" ", "_"));
                String mime = ext == null ? null : android.webkit.MimeTypeMap.getSingleton().getMimeTypeFromExtension(ext.toLowerCase());
                v.put(android.provider.MediaStore.MediaColumns.MIME_TYPE, mime == null ? "application/octet-stream" : mime);
                v.put(android.provider.MediaStore.MediaColumns.RELATIVE_PATH, android.os.Environment.DIRECTORY_DOWNLOADS + "/NotNow");
                v.put(android.provider.MediaStore.MediaColumns.IS_PENDING, 1);
                incomingUri = getContentResolver().insert(android.provider.MediaStore.Downloads.EXTERNAL_CONTENT_URI, v);
                incoming = incomingUri == null ? null : getContentResolver().openOutputStream(incomingUri);
            } else {
                java.io.File dir = getExternalFilesDir(android.os.Environment.DIRECTORY_DOWNLOADS);
                incomingFile = new java.io.File(dir, name);
                incoming = new java.io.FileOutputStream(incomingFile);
            }
        } catch (Exception e) {
            Diag.add("incoming file: " + e);
            incoming = null;
        }
        transfer = "↓ " + name + " 0%";
    }
    private void closeIncoming(boolean ok) {
        if (incoming == null && incomingName.isEmpty()) return;
        boolean kept = ok && incoming != null && incomingGot == incomingSize;
        try {
            if (incoming != null) incoming.close();
        } catch (java.io.IOException ignored) {
        }
        incoming = null;
        if (incomingUri != null) {
            if (kept) {
                android.content.ContentValues v = new android.content.ContentValues();
                v.put(android.provider.MediaStore.MediaColumns.IS_PENDING, 0);
                getContentResolver().update(incomingUri, v, null, null);
            } else {
                getContentResolver().delete(incomingUri, null, null);
            }
        } else if (incomingFile != null && !kept) {
            incomingFile.delete();
        }
        String name = incomingName;
        incomingName = "";
        incomingUri = null;
        incomingFile = null;
        remember((kept ? "↓ " : "✗ ") + name);
        transfer = kept ? S.t("Received: ", "Получено: ") + name : S.t("Not received: ", "Не получено: ") + name;
        if (kept) announceFile(name);
    }
    private void announceFile(String name) {
        NotificationManager nm = (NotificationManager) getSystemService(NOTIFICATION_SERVICE);
        if (Build.VERSION.SDK_INT >= 26) nm.createNotificationChannel(new NotificationChannel("files", S.t("Files from the computer", "Файлы с компьютера"), NotificationManager.IMPORTANCE_DEFAULT));
        Notification.Builder b = Build.VERSION.SDK_INT >= 26 ? new Notification.Builder(this, "files") : new Notification.Builder(this);
        b.setSmallIcon(R.drawable.ic_stat).setContentTitle(S.t("File from the computer", "Файл с компьютера")).setContentText(name + " — Downloads/NotNow").setAutoCancel(true);
        nm.notify(("file" + name).hashCode(), b.build());
    }

    // ---- files ----
    private void sendOne(Context c, Uri uri) {
        String name = "file";
        long size = -1;
        Cursor q = null;
        try {
            q = c.getContentResolver().query(uri, null, null, null, null);
            if (q != null && q.moveToFirst()) {
                int n = q.getColumnIndex(OpenableColumns.DISPLAY_NAME), s = q.getColumnIndex(OpenableColumns.SIZE);
                if (n >= 0 && !q.isNull(n)) name = q.getString(n);
                if (s >= 0 && !q.isNull(s)) size = q.getLong(s);
            }
        } catch (Exception ignored) {
        } finally {
            if (q != null) q.close();
        }
        InputStream in = null;
        try {
            in = c.getContentResolver().openInputStream(uri);
            if (in == null) throw new IOException("cannot open");
            if (size < 0) size = in.available();
            if (!connected()) { transfer = S.t("Not connected", "Нет связи с компьютером"); return; }
            fileAnswer = -1;
            transfer = name + " 0%";
            if (!sendNow(Link.FILE_BEGIN, new Link.Writer().str(name).u64(size).toBytes())) throw new IOException("lost");
            byte[] buffer = new byte[60000];
            long sent = 0;
            int n;
            while ((n = in.read(buffer)) > 0) {
                Link.Writer w = new Link.Writer();
                w.raw(java.util.Arrays.copyOf(buffer, n));
                if (!sendNow(Link.FILE_DATA, w.toBytes())) throw new IOException("lost");
                sent += n;
                transfer = name + " " + (size > 0 ? Math.min(99, (int) (sent * 100 / size)) : 0) + "%";
            }
            sendNow(Link.FILE_END, new byte[] {1});
            for (int i = 0; i < 100 && fileAnswer < 0; ++i) Thread.sleep(100);
            remember((fileAnswer == 1 ? "✓ " : "✗ ") + name);
            transfer = fileAnswer == 1 ? S.t("Sent: ", "Отправлено: ") + name
                     : S.t("The computer did not take ", "Компьютер не принял ") + name + (fileAnswer < 0 ? "" : S.t(" (receiving is off or no room)", " (приём выключен или нет места)"));
        } catch (Exception e) {
            transfer = S.t("Not sent: ", "Не отправлено: ") + name;
            remember("✗ " + name);
        } finally {
            try { if (in != null) in.close(); } catch (IOException ignored) { }
        }
    }
}
