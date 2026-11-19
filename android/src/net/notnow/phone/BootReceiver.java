package net.notnow.phone;

import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;

/** After a restart (or an update of the app) the link starts again when a computer is paired and the user did not turn that off. */
public final class BootReceiver extends BroadcastReceiver {
    @Override public void onReceive(Context context, Intent intent) {
        Prefs prefs = new Prefs(context);
        if (prefs.paired() && prefs.autoStart()) {
            try {
                LinkService.start(context);
            } catch (Exception ignored) { // Android may refuse a background start: the user opens the app once
            }
        }
    }
}
