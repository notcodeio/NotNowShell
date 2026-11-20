package net.notnow.phone;

import android.content.Context;
import android.content.SharedPreferences;
import android.os.Build;
import android.util.Base64;

/** What the phone remembers: who it is, the paired PC (address and secret) and what it shares. Private to the app (no backups). */
final class Prefs {
    private final SharedPreferences p;

    Prefs(Context c) { p = c.getApplicationContext().getSharedPreferences("notnow", Context.MODE_PRIVATE); }

    Link.Identity identity() {
        String id = p.getString("id", null);
        byte[] bytes;
        if (id == null) {
            bytes = Link.Identity.newId();
            p.edit().putString("id", Base64.encodeToString(bytes, Base64.NO_WRAP)).apply();
        } else bytes = Base64.decode(id, Base64.NO_WRAP);
        String name = p.getString("deviceName", null);
        if (name == null || name.isEmpty()) {
            String model = Build.MODEL == null ? "Android" : Build.MODEL;
            name = model.length() > 60 ? model.substring(0, 60) : model;
        }
        return new Link.Identity(bytes, name);
    }

    boolean paired() { return p.getString("secret", null) != null; }
    String host() { return p.getString("host", ""); }
    int port() { return p.getInt("port", Link.TCP_PORT); }
    String pcName() { return p.getString("pcName", ""); }
    byte[] secret() { String s = p.getString("secret", null); return s == null ? null : Base64.decode(s, Base64.NO_WRAP); }

    void savePairing(String host, int port, String pcName, byte[] secret) {
        p.edit().putString("host", host).putInt("port", port).putString("pcName", pcName)
                .putString("secret", Base64.encodeToString(secret, Base64.NO_WRAP)).apply();
    }
    void saveHost(String host, int port) { p.edit().putString("host", host).putInt("port", port).apply(); }
    void forget() { p.edit().remove("secret").remove("host").remove("pcName").remove("wake").apply(); }

    /** Hardware addresses of the computer's network cards (6 bytes each), learned while it was on: what Wake-on-LAN needs. */
    java.util.List<byte[]> wakeAddresses() {
        java.util.List<byte[]> list = new java.util.ArrayList<byte[]>();
        String s = p.getString("wake", "");
        for (String part : s.split(";"))
            if (part.length() == 12) {
                byte[] b = new byte[6];
                try {
                    for (int i = 0; i < 6; ++i) b[i] = (byte) Integer.parseInt(part.substring(i * 2, i * 2 + 2), 16);
                    list.add(b);
                } catch (NumberFormatException ignored) {
                }
            }
        return list;
    }
    void saveWakeAddresses(java.util.List<byte[]> macs) {
        StringBuilder s = new StringBuilder();
        for (byte[] m : macs) {
            if (s.length() > 0) s.append(';');
            for (byte x : m) s.append(String.format("%02x", x & 255));
        }
        p.edit().putString("wake", s.toString()).apply();
    }

    boolean shareClipboard() { return p.getBoolean("clip", true); }
    boolean mirrorNotifications() { return p.getBoolean("notify", true); }
    boolean autoStart() { return p.getBoolean("auto", true); }
    boolean haptic() { return p.getBoolean("haptic", true); } // a short tick on a tap
    void set(String key, boolean v) { p.edit().putBoolean(key, v).apply(); }
}
