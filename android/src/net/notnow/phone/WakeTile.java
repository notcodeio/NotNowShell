package net.notnow.phone;

import android.service.quicksettings.Tile;
import android.service.quicksettings.TileService;
import android.widget.Toast;
import java.util.List;

/** A tile of the quick settings shade: "Turn on PC" (Wake-on-LAN), without opening the app. */
public final class WakeTile extends TileService {
    @Override public void onStartListening() {
        Tile t = getQsTile();
        if (t != null) {
            t.setState(Tile.STATE_INACTIVE);
            t.updateTile();
        }
    }

    @Override public void onClick() {
        List<byte[]> macs = new Prefs(this).wakeAddresses();
        if (macs.isEmpty()) {
            Toast.makeText(this, S.t("Open NotNow while the computer is on once: it tells the phone how to wake it", "Откройте NotNow один раз при включённом компьютере: он сообщит телефону, как его будить"), Toast.LENGTH_LONG).show();
            return;
        }
        Wake.send(this, macs, count -> new android.os.Handler(android.os.Looper.getMainLooper()).post(() ->
                Toast.makeText(this, count > 0 ? S.t("Signal sent to the computer", "Сигнал отправлен компьютеру") : S.t("Could not send: is the phone on the home Wi-Fi?", "Не удалось отправить: телефон в домашней сети Wi-Fi?"), Toast.LENGTH_SHORT).show()));
    }
}
