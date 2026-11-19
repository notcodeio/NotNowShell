package net.notnow.phone;

import java.text.SimpleDateFormat;
import java.util.ArrayDeque;
import java.util.Date;
import java.util.Locale;

/** The last lines of what the link did, shown at the bottom of the screen so a problem can be described with a screenshot. Nothing is stored. */
final class Diag {
    private static final ArrayDeque<String> LINES = new ArrayDeque<String>();
    private static final SimpleDateFormat TIME = new SimpleDateFormat("HH:mm:ss", Locale.US);

    static synchronized void add(String line) {
        LINES.addLast(TIME.format(new Date()) + " " + line);
        while (LINES.size() > 40) LINES.removeFirst();
    }

    static synchronized String text() {
        StringBuilder b = new StringBuilder();
        for (String l : LINES) b.append(l).append('\n');
        return b.toString();
    }

    private Diag() {}
}
