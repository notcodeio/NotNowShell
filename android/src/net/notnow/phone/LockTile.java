package net.notnow.phone;

import android.service.quicksettings.Tile;
import android.service.quicksettings.TileService;
import android.widget.Toast;

/** A tile of the quick settings shade: lock the computer (needs the link; the app keeps it in the background). */
public final class LockTile extends TileService {
    @Override public void onStartListening() {
        Tile t = getQsTile();
        if (t != null) {
            t.setState(LinkService.connected() ? Tile.STATE_INACTIVE : Tile.STATE_UNAVAILABLE);
            t.updateTile();
        }
    }

    @Override public void onClick() {
        if (!LinkService.send(Link.KEY, new Link.Writer().str("lock").toBytes()))
            Toast.makeText(this, S.t("Not connected to the computer", "Нет связи с компьютером"), Toast.LENGTH_SHORT).show();
    }
}
