package net.notnow.phone;

import android.app.Activity;
import android.content.ClipData;
import android.content.Intent;
import android.net.Uri;
import android.os.Bundle;
import android.widget.Toast;
import java.util.ArrayList;
import java.util.List;

/**
 * "Share → NotNow": a link opens on the PC, other text goes to the PC's clipboard, files are sent to the PC's Downloads\NotNow Phone.
 * It shows nothing of its own (a short message at most) and closes at once.
 */
public final class ShareActivity extends Activity {
    @Override protected void onCreate(Bundle b) {
        super.onCreate(b);
        try {
            handle(getIntent());
        } catch (Exception e) {
            Toast.makeText(this, S.t("Could not send", "Не удалось отправить"), Toast.LENGTH_SHORT).show();
        }
        finish();
    }

    private void handle(Intent intent) {
        if (intent == null) return;
        LinkService.start(this);
        if (!LinkService.connected()) {
            Toast.makeText(this, S.t("Not connected to the computer", "Нет связи с компьютером"), Toast.LENGTH_LONG).show();
            return;
        }
        List<Uri> uris = new ArrayList<Uri>();
        if (Intent.ACTION_SEND.equals(intent.getAction())) {
            Uri stream = intent.getParcelableExtra(Intent.EXTRA_STREAM);
            if (stream != null) uris.add(stream);
            else {
                CharSequence text = intent.getCharSequenceExtra(Intent.EXTRA_TEXT);
                if (text != null) sendText(text.toString().trim());
                return;
            }
        } else if (Intent.ACTION_SEND_MULTIPLE.equals(intent.getAction())) {
            ArrayList<Uri> list = intent.getParcelableArrayListExtra(Intent.EXTRA_STREAM);
            if (list != null) uris.addAll(list);
        }
        if (!uris.isEmpty()) {
            LinkService.sendFiles(this, uris);
            Toast.makeText(this, S.t("Sending to the computer…", "Отправка на компьютер…"), Toast.LENGTH_SHORT).show();
        }
    }

    private void sendText(String text) {
        if (text.isEmpty()) return;
        boolean link = (text.startsWith("http://") || text.startsWith("https://")) && text.indexOf(' ') < 0 && text.indexOf('\n') < 0;
        if (link) {
            LinkService.send(Link.OPEN_URL, new Link.Writer().str(text).toBytes());
            Toast.makeText(this, S.t("Opened on the computer", "Открыто на компьютере"), Toast.LENGTH_SHORT).show();
        } else {
            LinkService.sendClipboardText(text);
            Toast.makeText(this, S.t("Copied to the computer", "Скопировано на компьютер"), Toast.LENGTH_SHORT).show();
        }
    }
}
