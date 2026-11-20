package net.notnow.phone;

import java.io.ByteArrayOutputStream;
import java.io.DataInputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.math.BigInteger;
import java.net.InetSocketAddress;
import java.net.Socket;
import java.nio.ByteBuffer;
import java.nio.charset.StandardCharsets;
import java.security.KeyFactory;
import java.security.KeyPair;
import java.security.KeyPairGenerator;
import java.security.MessageDigest;
import java.security.SecureRandom;
import java.security.interfaces.ECPublicKey;
import java.security.spec.ECGenParameterSpec;
import java.security.spec.ECParameterSpec;
import java.security.spec.ECPoint;
import java.security.spec.ECPublicKeySpec;
import java.util.Arrays;
import javax.crypto.Cipher;
import javax.crypto.KeyAgreement;
import javax.crypto.Mac;
import javax.crypto.spec.GCMParameterSpec;
import javax.crypto.spec.SecretKeySpec;

/**
 * The phone side of the NotNow link: the same wire format as src/phone_proto.hpp and src/phone_crypto.hpp (docs/PHONE.md).
 * Pure Java (no Android classes), so it is also run on a desktop JVM against the real PC server (android/test/LinkTest.java).
 */
public final class Link {
    public static final int VERSION = 1;
    public static final int TCP_PORT = 47390, DISCOVERY_PORT = 47391;
    public static final int MAX_FRAME = 4 << 20;

    // hello
    static final int HELLO = 1, WELCOME = 2;
    public static final int MODE_NORMAL = 0, MODE_PAIR = 1;
    public static final int STATUS_OK = 0, STATUS_UNKNOWN = 1, STATUS_BUSY = 2;
    // messages
    public static final int READY = 1, PAIR_CONFIRM = 2, PAIR_DENIED = 3, PING = 4, CLIP_TEXT = 10, NOTIFY = 11, NOTIFY_GONE = 12, KEY = 20, MOUSE = 21,
            CLICK = 22, SCROLL = 23, TYPE_TEXT = 24, TYPE_KEY = 25, OPEN_URL = 26, LAUNCH = 27, APPS_REQUEST = 28, APPS = 29, APP_ICON_REQUEST = 33, APP_ICON = 34, PC_FILE_BEGIN = 35, PC_FILE_DATA = 36, PC_FILE_END = 37, FILE_BEGIN = 30,
            FILE_DATA = 31, FILE_END = 32, INFO = 40, COMPUTER_REQUEST = 41, COMPUTER = 42, STATUS_REQUEST = 43, STATUS = 44;

    /** Where the link writes what it does (the phone app shows it; null on a desktop). */
    public interface Logger { void log(String line); }
    public static volatile Logger logger;
    static void trace(String line) { Logger l = logger; if (l != null) l.log(line); }

    /** What the owner of the link wants to hear. Called on the reading thread. */
    public interface Listener {
        void onPairNumber(String number); // pairing only: show it, ask "same number?"
        void onReady();
        void onMessage(int type, Reader payload);
        void onClosed(String reason);
    }

    /** Who we are: a random 16 byte id kept forever and a name shown on the PC. */
    public static final class Identity {
        public final byte[] id;
        public final String name;
        public Identity(byte[] id, String name) { this.id = id; this.name = name; }
        public static byte[] newId() { byte[] b = new byte[16]; new SecureRandom().nextBytes(b); return b; }
    }

    public static final class Writer {
        private final ByteArrayOutputStream out = new ByteArrayOutputStream();
        public Writer u8(int v) { out.write(v); return this; }
        public Writer u32(long v) { for (int s = 24; s >= 0; s -= 8) out.write((int) (v >> s)); return this; }
        public Writer i32(int v) { return u32(v & 0xFFFFFFFFL); }
        public Writer u64(long v) { for (int s = 56; s >= 0; s -= 8) out.write((int) (v >> s)); return this; }
        public Writer bytes(byte[] v) { u32(v.length); out.write(v, 0, v.length); return this; }
        public Writer bytes(byte[] v, int off, int len) { u32(len); out.write(v, off, len); return this; }
        public Writer str(String v) { return bytes(v.getBytes(StandardCharsets.UTF_8)); }
        public Writer raw(byte[] v) { out.write(v, 0, v.length); return this; }
        public byte[] toBytes() { return out.toByteArray(); }
    }

    public static final class Reader {
        private final byte[] data;
        private int at;
        private boolean ok = true;
        public Reader(byte[] data, int at) { this.data = data; this.at = at; }
        public boolean ok() { return ok; }
        public int left() { return ok ? data.length - at : 0; }
        private boolean take(int n) {
            if (!ok || n < 0 || n > data.length - at) { ok = false; return false; }
            at += n;
            return true;
        }
        public int u8() { return take(1) ? data[at - 1] & 0xFF : 0; }
        public long u32() { if (!take(4)) return 0; long v = 0; for (int i = 4; i >= 1; --i) v = (v << 8) | (data[at - i] & 0xFF); return v; }
        public int i32() { return (int) u32(); }
        public long u64() { if (!take(8)) return 0; long v = 0; for (int i = 8; i >= 1; --i) v = (v << 8) | (data[at - i] & 0xFF); return v; }
        public byte[] bytes(int limit) {
            long n = u32();
            if (!ok || n > limit || !take((int) n)) { ok = false; return new byte[0]; }
            return Arrays.copyOfRange(data, at - (int) n, at);
        }
        public String str(int limit) { return new String(bytes(limit), StandardCharsets.UTF_8); }
        public byte[] raw(int n) { return take(n) ? Arrays.copyOfRange(data, at - n, at) : new byte[0]; }
    }

    // ---- crypto ----
    static byte[] hmac(byte[] key, byte[] data) throws Exception {
        Mac mac = Mac.getInstance("HmacSHA256");
        mac.init(new SecretKeySpec(key, "HmacSHA256"));
        return mac.doFinal(data);
    }
    static byte[] sha256(byte[] data) throws Exception { return MessageDigest.getInstance("SHA-256").digest(data); }
    static byte[] concat(byte[]... parts) {
        int n = 0;
        for (byte[] p : parts) n += p.length;
        byte[] out = new byte[n];
        int at = 0;
        for (byte[] p : parts) { System.arraycopy(p, 0, out, at, p.length); at += p.length; }
        return out;
    }
    static byte[] fixed32(BigInteger v) {
        byte[] raw = v.toByteArray(), out = new byte[32];
        int copy = Math.min(raw.length, 32);
        System.arraycopy(raw, raw.length - copy, out, 32 - copy, copy);
        return out;
    }
    static byte[] publicBytes(ECPublicKey key) {
        ECPoint w = key.getW();
        return concat(new byte[] {4}, fixed32(w.getAffineX()), fixed32(w.getAffineY()));
    }
    // y^2 = x^3 + ax + b (mod p): a point that is not on the curve is refused (invalid-curve attack)
    static ECPublicKey peerKey(byte[] pub, ECParameterSpec params) throws Exception {
        if (pub.length != 65 || pub[0] != 4) throw new IOException("bad public key");
        BigInteger x = new BigInteger(1, Arrays.copyOfRange(pub, 1, 33)), y = new BigInteger(1, Arrays.copyOfRange(pub, 33, 65));
        BigInteger p = ((java.security.spec.ECFieldFp) params.getCurve().getField()).getP();
        BigInteger left = y.multiply(y).mod(p);
        BigInteger right = x.pow(3).add(params.getCurve().getA().multiply(x)).add(params.getCurve().getB()).mod(p);
        if (!left.equals(right) || x.compareTo(p) >= 0 || y.compareTo(p) >= 0) throw new IOException("point not on curve");
        return (ECPublicKey) KeyFactory.getInstance("EC").generatePublic(new ECPublicKeySpec(new ECPoint(x, y), params));
    }
    static byte[] nonce(long counter) {
        return ByteBuffer.allocate(12).putInt(0).putLong(counter).array();
    }
    static byte[] seal(byte[] key, long counter, byte[] plain) throws Exception {
        Cipher c = Cipher.getInstance("AES/GCM/NoPadding");
        c.init(Cipher.ENCRYPT_MODE, new SecretKeySpec(key, "AES"), new GCMParameterSpec(128, nonce(counter)));
        byte[] cipher = c.doFinal(plain); // cipher text followed by the 16 byte tag, like the PC
        return concat(ByteBuffer.allocate(8).putLong(counter).array(), cipher);
    }
    static byte[] open(byte[] key, byte[] sealed, long[] counterOut) throws Exception {
        if (sealed.length < 8 + 16) throw new IOException("short");
        long counter = ByteBuffer.wrap(sealed, 0, 8).getLong();
        Cipher c = Cipher.getInstance("AES/GCM/NoPadding");
        c.init(Cipher.DECRYPT_MODE, new SecretKeySpec(key, "AES"), new GCMParameterSpec(128, nonce(counter)));
        counterOut[0] = counter;
        return c.doFinal(sealed, 8, sealed.length - 8);
    }
    public static String pairingNumber(byte[] hash) {
        long v = ((hash[0] & 0xFFL) << 24) | ((hash[1] & 0xFFL) << 16) | ((hash[2] & 0xFFL) << 8) | (hash[3] & 0xFFL);
        return String.format("%06d", v % 1000000L);
    }

    // ---- the connection ----
    private final Socket socket;
    private final InputStream in;
    private final OutputStream out;
    private byte[] sendKey, receiveKey;
    private long sendCounter = 0, lastReceived = 0;
    private final Object sendLock = new Object();
    private volatile boolean closed = false;
    /** The secret to keep after a pairing (valid once onReady was called in pairing mode). */
    public byte[] secret;
    public String pcName = "";
    private boolean pairing;
    private byte[] storedSecret;
    private Listener listener;
    private volatile boolean pairConfirmedByPhone = false;

    private Link(Socket socket) throws IOException {
        this.socket = socket;
        this.in = socket.getInputStream();
        this.out = socket.getOutputStream();
    }

    /**
     * Connects and does the handshake. Throws on any failure (the message says why). `storedSecret` null = pairing.
     * After this returns, call start(listener).
     */
    public static Link open(String host, int port, Identity me, byte[] storedSecret, int timeoutMs) throws Exception {
        Socket s = new Socket();
        s.connect(new InetSocketAddress(host, port), timeoutMs);
        s.setTcpNoDelay(true);
        s.setSoTimeout(timeoutMs);
        Link link = new Link(s);
        try {
            link.handshake(me, storedSecret);
        } catch (Exception e) {
            link.close();
            throw e;
        }
        return link;
    }

    private byte[] readFrame() throws IOException {
        DataInputStream d = new DataInputStream(in);
        int n = d.readInt();
        if (n < 0 || n > MAX_FRAME + 64) throw new IOException("frame too big");
        byte[] b = new byte[n];
        d.readFully(b);
        return b;
    }
    private void writeFrame(byte[] body) throws IOException {
        byte[] f = concat(ByteBuffer.allocate(4).putInt(body.length).array(), body);
        out.write(f);
        out.flush();
    }
    private void handshake(Identity me, byte[] stored) throws Exception {
        pairing = stored == null;
        storedSecret = stored;
        KeyPairGenerator g = KeyPairGenerator.getInstance("EC");
        g.initialize(new ECGenParameterSpec("secp256r1"));
        KeyPair kp = g.generateKeyPair();
        byte[] myPublic = publicBytes((ECPublicKey) kp.getPublic());
        byte[] hello = new Writer().u8(HELLO).u8(VERSION).raw(me.id).str(me.name).raw(myPublic).u8(pairing ? MODE_PAIR : MODE_NORMAL).toBytes();
        writeFrame(hello);
        trace("hello sent");
        byte[] welcome = readFrame();
        Reader r = new Reader(welcome, 0);
        if (r.u8() != WELCOME || r.u8() != VERSION) throw new IOException("not a NotNow PC");
        r.raw(16);
        pcName = r.str(100);
        byte[] pcPublic = r.raw(65);
        int status = r.u8();
        if (!r.ok()) throw new IOException("bad welcome");
        trace("welcome from " + pcName + ", status " + status);
        if (status == STATUS_UNKNOWN) throw new IOException(pairing ? "pairing is not open on the PC" : "unknown phone");
        if (status != STATUS_OK) throw new IOException("busy");
        KeyAgreement ka = KeyAgreement.getInstance("ECDH");
        ka.init(kp.getPrivate());
        ka.doPhase(peerKey(pcPublic, ((ECPublicKey) kp.getPublic()).getParams()), true);
        byte[] shared = ka.generateSecret();
        byte[] transcript = sha256(concat(hello, welcome));
        byte[] ikm = hmac(stored == null ? new byte[32] : stored, concat(shared, transcript));
        sendKey = hmac(ikm, "notnow c2s".getBytes(StandardCharsets.US_ASCII));
        receiveKey = hmac(ikm, "notnow s2c".getBytes(StandardCharsets.US_ASCII));
        secret = hmac(ikm, "notnow secret".getBytes(StandardCharsets.US_ASCII));
        pairingNumberValue = pairing ? pairingNumber(sha256(concat(myPublic, pcPublic))) : null;
        trace("keys ready" + (pairing ? ", number " + pairingNumberValue : ""));
    }
    private String pairingNumberValue;
    public String pairingNumber() { return pairingNumberValue; }

    public synchronized void send(int type, byte[] payload) throws IOException {
        synchronized (sendLock) {
            if (closed) throw new IOException("closed");
            try {
                byte[] plain = concat(new byte[] {(byte) type}, payload);
                writeFrame(seal(sendKey, ++sendCounter, plain));
            } catch (IOException e) {
                throw e;
            } catch (Exception e) {
                throw new IOException(e);
            }
        }
    }
    public void send(int type) throws IOException { send(type, new byte[0]); }

    /** Starts reading. In pairing mode the listener first gets onPairNumber; confirmPairing/denyPairing answer it; onReady comes after both said yes. */
    public void start(final Listener l) {
        listener = l;
        Thread t = new Thread(new Runnable() { public void run() { loop(); } }, "notnow-link");
        t.setDaemon(true);
        t.start();
    }

    public void confirmPairing(boolean same) {
        try {
            send(same ? PAIR_CONFIRM : PAIR_DENIED);
            pairConfirmedByPhone = same;
            trace("sent: " + (same ? "same" : "different"));
        } catch (Exception e) {
            trace("could not send the answer: " + e);
        }
    }

    private void loop() {
        String reason = "closed";
        try {
            socket.setSoTimeout(0);
            if (pairing) listener.onPairNumber(pairingNumberValue);
            boolean pcConfirmed = false, ready = false;
            if (!pairing) { // the PC's Ready first, ours back
                ready = true;
            }
            socket.setSoTimeout(pairing ? 130000 : 60000); // while the user compares the numbers the PC says nothing for up to two minutes
            boolean sentReady = false;
            while (!closed) {
                byte[] f = readFrame();
                long[] c = new long[1];
                byte[] plain = open(receiveKey, f, c);
                if (c[0] <= lastReceived || plain.length == 0) throw new IOException("replay");
                lastReceived = c[0];
                int type = plain[0] & 0xFF;
                if (type != PING) trace("got message " + type);
                if (type == READY) {
                    if (!sentReady) { send(READY); sentReady = true; }
                    if (!ready) { ready = true; }
                    listener.onReady();
                    socket.setSoTimeout(60000);
                    continue;
                }
                if (type == PAIR_CONFIRM) { pcConfirmed = true; continue; }
                if (type == PAIR_DENIED) { reason = "pairing refused"; break; }
                if (type == PING) { send(PING); continue; }
                listener.onMessage(type, new Reader(plain, 1));
            }
        } catch (Exception e) {
            reason = e.getMessage() == null ? e.getClass().getSimpleName() : e.getMessage();
            trace("connection ended: " + e.getClass().getSimpleName() + " " + e.getMessage());
        }
        close();
        listener.onClosed(reason);
    }

    public boolean isClosed() { return closed; }
    public void close() {
        closed = true;
        try { socket.close(); } catch (IOException ignored) { }
    }

    /** Looks for NotNow PCs on the local network: a broadcast "NOTNOW?" answered with "NOTNOW!" + port + name. Returns host, port, name triples. */
    public static java.util.List<String[]> discover(int waitMs) {
        java.util.List<String[]> found = new java.util.ArrayList<String[]>();
        try (java.net.DatagramSocket s = new java.net.DatagramSocket()) {
            s.setBroadcast(true);
            s.setSoTimeout(300);
            byte[] ask = "NOTNOW?".getBytes(StandardCharsets.US_ASCII);
            s.send(new java.net.DatagramPacket(ask, ask.length, java.net.InetAddress.getByName("255.255.255.255"), DISCOVERY_PORT));
            long end = System.currentTimeMillis() + waitMs;
            while (System.currentTimeMillis() < end) {
                byte[] buf = new byte[512];
                java.net.DatagramPacket p = new java.net.DatagramPacket(buf, buf.length);
                try {
                    s.receive(p);
                } catch (java.net.SocketTimeoutException e) {
                    continue;
                }
                byte[] data = Arrays.copyOf(p.getData(), p.getLength());
                if (data.length < 9 || !new String(data, 0, 7, StandardCharsets.US_ASCII).equals("NOTNOW!")) continue;
                int port = ((data[7] & 0xFF) << 8) | (data[8] & 0xFF);
                String name = new String(data, 9, data.length - 9, StandardCharsets.UTF_8);
                found.add(new String[] {p.getAddress().getHostAddress(), String.valueOf(port), name});
            }
        } catch (Exception ignored) {
        }
        return found;
    }
}
