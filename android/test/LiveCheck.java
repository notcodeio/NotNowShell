import java.nio.file.Files;
import java.nio.file.Paths;
import java.util.concurrent.CountDownLatch;
import java.util.concurrent.TimeUnit;
import net.notnow.phone.Link;

/** Reconnects as the phone that LinkTest paired and does what a person would do: argument 3 is the action. Usage: LiveCheck <port> <state file> <action> */
public class LiveCheck {
    static byte[] unhex(String s) { byte[] b = new byte[s.length() / 2]; for (int i = 0; i < b.length; ++i) b[i] = (byte) Integer.parseInt(s.substring(2 * i, 2 * i + 2), 16); return b; }
    public static void main(String[] a) throws Exception {
        String[] lines = new String(Files.readAllBytes(Paths.get(a[1])), "UTF-8").split("\n");
        Link.Identity me = new Link.Identity(unhex(lines[0]), "Java test phone");
        final CountDownLatch ready = new CountDownLatch(1);
        Link link = Link.open("127.0.0.1", Integer.parseInt(a[0]), me, unhex(lines[1]), 3000);
        link.start(new Link.Listener() {
            public void onPairNumber(String n) { }
            public void onReady() { ready.countDown(); }
            public void onMessage(int type, Link.Reader r) {
                if (type == Link.CLIP_TEXT) System.out.println("PHONE GOT CLIP " + r.str(1 << 20));
                else if (type == Link.APPS) { long n = r.u32(); StringBuilder b = new StringBuilder("PHONE GOT APPS "); for (long i = 0; i < n; ++i) b.append(r.str(100)).append(','); System.out.println(b); }
                else System.out.println("PHONE GOT type " + type);
            }
            public void onClosed(String reason) { System.out.println("CLOSED " + reason); }
        });
        if (!ready.await(10, TimeUnit.SECONDS)) { System.out.println("NOT READY"); System.exit(1); }
        System.out.println("READY");
        String action = a[2];
        if (action.equals("notify")) link.send(Link.NOTIFY, new Link.Writer().str("k9").str("Telegram").str("Мама").str("Купи хлеб, пожалуйста").toBytes());
        if (action.equals("clip")) link.send(Link.CLIP_TEXT, new Link.Writer().str("текст с телефона: привет").toBytes());
        if (action.equals("launch")) { link.send(Link.APPS_REQUEST); Thread.sleep(500); link.send(Link.LAUNCH, new Link.Writer().str("Notepad").toBytes()); }
        if (action.equals("wait")) Thread.sleep(Integer.parseInt(a[3]) * 1000);
        Thread.sleep(2500);
        link.close();
        System.exit(0);
    }
}
