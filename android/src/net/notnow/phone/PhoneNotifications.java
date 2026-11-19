package net.notnow.phone;

import android.app.Notification;
import android.content.pm.ApplicationInfo;
import android.content.pm.PackageManager;
import android.os.Bundle;
import android.service.notification.NotificationListenerService;
import android.service.notification.StatusBarNotification;

/**
 * Sends the phone's notifications to the PC while the link is up and the user shares them. Not sent: ongoing ones (music, calls in progress,
 * this app's own), group summaries, and notifications an app marked secret on the lock screen. Nothing is stored on the phone.
 */
public final class PhoneNotifications extends NotificationListenerService {
    @Override public void onNotificationPosted(StatusBarNotification sbn) {
        try {
            if (!LinkService.connected() || !new Prefs(this).mirrorNotifications()) return;
            Notification n = sbn.getNotification();
            if (n == null || getPackageName().equals(sbn.getPackageName())) return;
            if ((n.flags & (Notification.FLAG_ONGOING_EVENT | Notification.FLAG_GROUP_SUMMARY | Notification.FLAG_FOREGROUND_SERVICE)) != 0) return;
            if (n.visibility == Notification.VISIBILITY_SECRET) return;
            Bundle e = n.extras;
            CharSequence title = e.getCharSequence(Notification.EXTRA_TITLE), text = e.getCharSequence(Notification.EXTRA_BIG_TEXT);
            if (text == null) text = e.getCharSequence(Notification.EXTRA_TEXT);
            if ((title == null || title.length() == 0) && (text == null || text.length() == 0)) return;
            String app = sbn.getPackageName();
            try {
                PackageManager pm = getPackageManager();
                ApplicationInfo info = pm.getApplicationInfo(sbn.getPackageName(), 0);
                app = String.valueOf(pm.getApplicationLabel(info));
            } catch (Exception ignored) {
            }
            LinkService.send(Link.NOTIFY, new Link.Writer().str(cut(sbn.getKey(), 150)).str(cut(app, 100)).str(cut(title == null ? "" : title.toString(), 400))
                    .str(cut(text == null ? "" : text.toString(), 1500)).toBytes());
        } catch (Exception ignored) {
        }
    }

    @Override public void onNotificationRemoved(StatusBarNotification sbn) {
        try {
            if (LinkService.connected() && new Prefs(this).mirrorNotifications()) LinkService.send(Link.NOTIFY_GONE, new Link.Writer().str(cut(sbn.getKey(), 150)).toBytes());
        } catch (Exception ignored) {
        }
    }

    private static String cut(String s, int n) { return s.length() > n ? s.substring(0, n) : s; }
}
