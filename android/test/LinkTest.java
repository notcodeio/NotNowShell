import java.util.List;
import java.util.concurrent.CountDownLatch;
import java.util.concurrent.TimeUnit;
import net.notnow.phone.Link;

/** Desktop JVM check of the phone side against the real PC server (tests/phone_harness.cpp). Usage: LinkTest <port> <discovery port> */
public class LinkTest {
    static String hex(byte[] b) { StringBuilder s = new StringBuilder(); for (byte x : b) s.append(String.format("%02x", x)); return s.toString(); }
    static int checks = 0, failed = 0;
    static void check(boolean ok, String text) {
        ++checks;
        if (!ok) { ++failed; System.out.println("FAIL " + text); } else System.out.println("ok   " + text);
    }
    static final class Listen implements Link.Listener {
        final CountDownLatch ready = new CountDownLatch(1), closed = new CountDownLatch(1);
        volatile String number, closedReason;
        final java.util.List<String> got = new java.util.concurrent.CopyOnWriteArrayList<String>();
        Link link;
        boolean autoConfirm;
        public void onPairNumber(String n) { number = n; if (autoConfirm) link.confirmPairing(true); }
        public void onReady() { ready.countDown(); }
        public void onMessage(int type, Link.Reader r) {
            if (type == Link.CLIP_TEXT) got.add("clip:" + r.str(1 << 20));
            else if (type == Link.APPS) { long n = r.u32(); StringBuilder b = new StringBuilder("apps:"); for (long i = 0; i < n; ++i) b.append(r.str(100)).append(','); got.add(b.toString()); }
            else if (type == Link.FILE_END) got.add("fileend:" + r.u8());
        }
        public void onClosed(String reason) { closedReason = reason; closed.countDown(); }
    }
    public static void main(String[] args) throws Exception {
        int port = Integer.parseInt(args[0]);
        Link.Identity me = new Link.Identity(Link.Identity.newId(), "Java test phone");
        // pairing
        Listen a = new Listen();
        a.autoConfirm = true;
        Link pairing = Link.open("127.0.0.1", port, me, null, 3000);
        a.link = pairing;
        pairing.start(a);
        check(a.ready.await(60, TimeUnit.SECONDS), "pairing ends in a ready connection");
        check(a.number != null && a.number.length() == 6, "the phone got a six digit number: " + a.number);
        check(pairing.pcName.length() > 0, "the PC name is known: " + pairing.pcName);
        byte[] secret = pairing.secret;
        String stateFile = args.length > 2 ? args[2] : args.length > 1 ? args[1] : null;
        if (stateFile != null) { // keep the phone's identity for LiveCheck
            java.nio.file.Files.write(java.nio.file.Paths.get(stateFile), (hex(me.id) + "\n" + hex(secret) + "\n").getBytes("UTF-8"));
        }
        check(secret != null && secret.length == 32, "a 32 byte secret to keep");
        pairing.close();
        a.closed.await(3, TimeUnit.SECONDS);
        // reconnect with the secret
        Listen b = new Listen();
        Link link = Link.open("127.0.0.1", port, me, secret, 3000);
        b.link = link;
        link.start(b);
        check(b.ready.await(10, TimeUnit.SECONDS), "a paired phone reconnects");
        link.send(Link.CLIP_TEXT, new Link.Writer().str("привет с телефона").toBytes());
        link.send(Link.NOTIFY, new Link.Writer().str("k1").str("Chat").str("Mama").str("Bread?").toBytes());
        link.send(Link.KEY, new Link.Writer().str("playpause").toBytes());
        link.send(Link.MOUSE, new Link.Writer().i32(12).i32(-3).toBytes());
        link.send(Link.CLICK, new Link.Writer().u8(0).u8(1).toBytes());
        link.send(Link.SCROLL, new Link.Writer().i32(-20).toBytes());
        link.send(Link.TYPE_TEXT, new Link.Writer().str("hello").toBytes());
        link.send(Link.OPEN_URL, new Link.Writer().str("https://example.com/").toBytes());
        link.send(Link.INFO, new Link.Writer().str("Pixel").i32(55).u8(0).toBytes());
        link.send(Link.APPS_REQUEST);
        byte[] data = new byte[200000];
        java.util.Arrays.fill(data, (byte) 'z');
        link.send(Link.FILE_BEGIN, new Link.Writer().str("photo.jpg").u64(data.length).toBytes());
        for (int at = 0; at < data.length; at += 60000) link.send(Link.FILE_DATA, java.util.Arrays.copyOfRange(data, at, Math.min(data.length, at + 60000)));
        link.send(Link.FILE_END, new byte[] {1});
        long end = System.currentTimeMillis() + 5000;
        while (System.currentTimeMillis() < end && b.got.size() < 2) Thread.sleep(50);
        check(b.got.contains("apps:Notepad,Calculator,") || b.got.contains("apps:Notepad,"), "the program list came back");
        check(b.got.contains("fileend:1"), "the PC said the file arrived");
        // a wrong secret
        Link.Identity me2 = me;
        byte[] wrong = new byte[32];
        Link bad = Link.open("127.0.0.1", port, me2, wrong, 3000);
        Listen c = new Listen();
        bad.start(c);
        check(!c.ready.await(3, TimeUnit.SECONDS), "a wrong secret never becomes ready");
        bad.close();
        // not on the list
        boolean refused = false;
        try { Link.open("127.0.0.1", port, new Link.Identity(Link.Identity.newId(), "stranger"), new byte[32], 3000); } catch (Exception e) { refused = e.getMessage() != null; }
        check(refused, "an unknown phone is refused");
        List<String[]> found = Link.discover(1500);
        System.out.println("discovered: " + found.size());
        for (String[] f : found) System.out.println("  " + f[0] + " " + f[1] + " " + f[2]);
        link.close();
        System.out.println(checks + " java link checks, " + failed + " failed");
        System.exit(failed == 0 ? 0 : 1);
    }
}
