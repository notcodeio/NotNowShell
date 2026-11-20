package net.notnow.phone;

import android.content.Context;
import android.net.ConnectivityManager;
import android.net.LinkAddress;
import android.net.LinkProperties;
import android.net.Network;
import android.net.NetworkCapabilities;
import java.net.DatagramPacket;
import java.net.DatagramSocket;
import java.net.Inet4Address;
import java.net.InetAddress;
import java.util.ArrayList;
import java.util.List;

/**
 * Switches the computer on over the home network (Wake-on-LAN): a "magic packet" (six 0xFF bytes and the card's hardware address
 * sixteen times) as a UDP broadcast. The computer must be on the same network, wired, and have the feature on in its BIOS and its network
 * card settings. The addresses come from the computer (Link.COMPUTER) while it is on and are kept in Prefs.
 */
final class Wake {
    private Wake() {}

    /** The packet for one hardware address (6 bytes); null for anything else. Pure, also used by the desktop test. */
    static byte[] packet(byte[] mac) {
        if (mac == null || mac.length != 6) return null;
        byte[] p = new byte[102];
        for (int i = 0; i < 6; ++i) p[i] = (byte) 0xFF;
        for (int i = 0; i < 16; ++i) System.arraycopy(mac, 0, p, 6 + i * 6, 6);
        return p;
    }

    /** The broadcast address of an IPv4 network: the address with every host bit set. */
    static InetAddress broadcastOf(Inet4Address address, int prefix) {
        byte[] b = address.getAddress();
        int mask = prefix <= 0 ? 0 : prefix >= 32 ? -1 : -1 << (32 - prefix);
        for (int i = 0; i < 4; ++i) b[i] |= (byte) (~(mask >>> (24 - 8 * i)));
        try {
            return InetAddress.getByAddress(b);
        } catch (Exception e) {
            return null;
        }
    }

    /**
     * The home network itself (Wi-Fi or Ethernet), not the default network: with a VPN on, the default network is the tunnel and a
     * broadcast sent into it never reaches the home network.
     */
    private static Network home(Context c) {
        try {
            ConnectivityManager cm = (ConnectivityManager) c.getSystemService(Context.CONNECTIVITY_SERVICE);
            if (cm == null) return null;
            for (Network n : cm.getAllNetworks()) {
                NetworkCapabilities nc = cm.getNetworkCapabilities(n);
                if (nc != null && !nc.hasTransport(NetworkCapabilities.TRANSPORT_VPN)
                        && (nc.hasTransport(NetworkCapabilities.TRANSPORT_WIFI) || nc.hasTransport(NetworkCapabilities.TRANSPORT_ETHERNET)))
                    return n;
            }
            return cm.getActiveNetwork();
        } catch (Exception e) {
            return null;
        }
    }

    /** Where to send: the broadcast of the home network, and the general one. */
    private static List<InetAddress> targets(Context c, Network n) {
        List<InetAddress> list = new ArrayList<InetAddress>();
        try {
            ConnectivityManager cm = (ConnectivityManager) c.getSystemService(Context.CONNECTIVITY_SERVICE);
            LinkProperties lp = n == null ? null : cm.getLinkProperties(n);
            if (lp != null)
                for (LinkAddress la : lp.getLinkAddresses())
                    if (la.getAddress() instanceof Inet4Address) {
                        InetAddress b = broadcastOf((Inet4Address) la.getAddress(), la.getPrefixLength());
                        if (b != null) list.add(b);
                    }
            list.add(InetAddress.getByName("255.255.255.255"));
        } catch (Exception ignored) {
        }
        return list;
    }

    /** Sends the packet for every known address, to ports 9 and 7, from a background thread. `done` runs on that thread with how many were sent. */
    static void send(final Context c, final List<byte[]> macs, final java.util.function.IntConsumer done) {
        final Context app = c.getApplicationContext();
        new Thread(new Runnable() {
            public void run() {
                int sent = 0;
                DatagramSocket s = null;
                try {
                    s = new DatagramSocket();
                    s.setBroadcast(true);
                    Network lan = home(app);
                    if (lan != null) {
                        try {
                            lan.bindSocket(s); // the packet leaves through the home network even when a VPN is on
                        } catch (Exception ignored) {
                        }
                    }
                    List<InetAddress> to = targets(app, lan);
                    for (byte[] mac : macs) {
                        byte[] p = packet(mac);
                        if (p == null) continue;
                        for (InetAddress a : to)
                            for (int port : new int[] {9, 7}) {
                                try {
                                    s.send(new DatagramPacket(p, p.length, a, port));
                                    ++sent;
                                } catch (Exception ignored) {
                                }
                            }
                    }
                } catch (Exception ignored) {
                } finally {
                    if (s != null) s.close();
                }
                if (done != null) done.accept(sent);
            }
        }, "notnow-wake").start();
    }
}
