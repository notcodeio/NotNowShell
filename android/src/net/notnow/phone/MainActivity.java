package net.notnow.phone;

import android.Manifest;
import android.app.Activity;
import android.app.AlertDialog;
import android.content.ClipData;
import android.content.ClipboardManager;
import android.content.ComponentName;
import android.content.Context;
import android.content.Intent;
import android.content.pm.PackageManager;
import android.graphics.Color;
import android.graphics.Typeface;
import android.graphics.drawable.GradientDrawable;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.provider.Settings;
import android.text.InputType;
import android.view.Gravity;
import android.view.View;
import android.view.ViewGroup;
import android.widget.Button;
import android.widget.EditText;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.Switch;
import android.widget.TextView;
import android.widget.Toast;
import java.util.ArrayList;
import java.util.List;

/** The one screen: the computer (find, pair, forget), the remote (touchpad, media, keyboard, programs, links), files and the options. */
public final class MainActivity extends Activity {
    private static final int BG = 0xFF14161C, CARD = 0xFF1E2128, TEXT = 0xFFE8EAF0, MUTED = 0xFF9AA0AE, ACCENT = 0xFF8AA4F0, ON_ACCENT = 0xFF10131A, GOOD = 0xFF7BD88F;
    private static final int PICK_FILES = 7;

    private Prefs prefs;
    private final Handler handler = new Handler(Looper.getMainLooper());
    private TextView status, problem, numberView, transferView, notifyState, waitView, logView;
    private LinearLayout answersRow;
    private LinearLayout findCard, pairCard, pairedCard, remote, found;
    private EditText hostField;
    private Button findButton;
    private int shownApps = 0;
    private boolean searching = false;

    private float dp(float v) { return v * getResources().getDisplayMetrics().density; }

    private TextView label(String text, float size, int color, boolean bold) {
        TextView t = new TextView(this);
        t.setText(text);
        t.setTextSize(size);
        t.setTextColor(color);
        if (bold) t.setTypeface(Typeface.DEFAULT_BOLD);
        return t;
    }
    private LinearLayout card() {
        LinearLayout l = new LinearLayout(this);
        l.setOrientation(LinearLayout.VERTICAL);
        int p = (int) dp(14);
        l.setPadding(p, p, p, p);
        GradientDrawable g = new GradientDrawable();
        g.setColor(CARD);
        g.setCornerRadius(dp(14));
        l.setBackground(g);
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        lp.setMargins(0, 0, 0, (int) dp(12));
        l.setLayoutParams(lp);
        return l;
    }
    private Button button(String text, boolean primary, View.OnClickListener click) {
        Button b = new Button(this);
        b.setText(text);
        b.setAllCaps(false);
        b.setTextColor(primary ? ON_ACCENT : TEXT);
        GradientDrawable g = new GradientDrawable();
        g.setColor(primary ? ACCENT : 0xFF2B2F39);
        g.setCornerRadius(dp(10));
        b.setBackground(g);
        b.setOnClickListener(click);
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, (int) dp(46));
        lp.setMargins(0, (int) dp(6), 0, 0);
        b.setLayoutParams(lp);
        return b;
    }
    private LinearLayout row() {
        LinearLayout r = new LinearLayout(this);
        r.setOrientation(LinearLayout.HORIZONTAL);
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        r.setLayoutParams(lp);
        return r;
    }
    private Button small(String text, View.OnClickListener click) {
        Button b = button(text, false, click);
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(0, (int) dp(46), 1f);
        lp.setMargins((int) dp(3), (int) dp(6), (int) dp(3), 0);
        b.setLayoutParams(lp);
        b.setPadding(0, 0, 0, 0);
        return b;
    }
    private EditText field(String hint) {
        EditText e = new EditText(this);
        e.setHint(hint);
        e.setHintTextColor(MUTED);
        e.setTextColor(TEXT);
        e.setSingleLine(true);
        return e;
    }
    private Switch toggle(String text, boolean on, final String key) {
        Switch s = new Switch(this);
        s.setText(text);
        s.setTextColor(TEXT);
        s.setChecked(on);
        s.setPadding(0, (int) dp(8), 0, (int) dp(8));
        s.setOnCheckedChangeListener((v, checked) -> prefs.set(key, checked));
        return s;
    }

    @Override protected void onCreate(Bundle b) {
        super.onCreate(b);
        prefs = new Prefs(this);
        if (Build.VERSION.SDK_INT >= 33 && checkSelfPermission(Manifest.permission.POST_NOTIFICATIONS) != PackageManager.PERMISSION_GRANTED)
            requestPermissions(new String[] {Manifest.permission.POST_NOTIFICATIONS}, 1);
        LinkService.start(this);

        ScrollView scroll = new ScrollView(this);
        scroll.setBackgroundColor(BG);
        LinearLayout page = new LinearLayout(this);
        page.setOrientation(LinearLayout.VERTICAL);
        int pad = (int) dp(16);
        page.setPadding(pad, pad + (int) dp(24), pad, pad);
        scroll.addView(page);
        setContentView(scroll);

        page.addView(label("NotNow", 26, TEXT, true));
        status = label("", 15, MUTED, false);
        status.setPadding(0, 0, 0, (int) dp(14));
        page.addView(status);

        // ---- the computer ----
        findCard = card();
        findCard.addView(label(S.t("Connect to a computer", "Подключение к компьютеру"), 17, TEXT, true));
        findCard.addView(label(S.t("On the PC open NotNow → Phone → Connect a phone. Then tap the button below.", "На компьютере откройте NotNow → Телефон → Подключить телефон. Затем нажмите кнопку ниже."), 14, MUTED, false));
        findButton = button(S.t("Find computer", "Найти компьютер"), true, v -> find());
        findCard.addView(findButton);
        found = new LinearLayout(this);
        found.setOrientation(LinearLayout.VERTICAL);
        findCard.addView(found);
        hostField = field(S.t("or the PC's address, e.g. 192.168.1.20", "или адрес компьютера, например 192.168.1.20"));
        hostField.setInputType(InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_VARIATION_URI);
        findCard.addView(hostField);
        findCard.addView(button(S.t("Connect by address", "Подключиться по адресу"), false, v -> {
            String host = hostField.getText().toString().trim();
            if (host.isEmpty()) { Toast.makeText(this, S.t("Type the address first", "Сначала введите адрес"), Toast.LENGTH_SHORT).show(); return; }
            LinkService.pairWith(host, Link.TCP_PORT);
        }));
        problem = label("", 14, 0xFFEB8C8C, false);
        findCard.addView(problem);
        page.addView(findCard);

        pairCard = card();
        pairCard.addView(label(S.t("Is this the same number as on the computer?", "Это то же число, что на компьютере?"), 16, TEXT, true));
        numberView = label("", 40, TEXT, true);
        numberView.setGravity(Gravity.CENTER);
        numberView.setPadding(0, (int) dp(10), 0, (int) dp(6));
        pairCard.addView(numberView);
        LinearLayout answers = row();
        answers.addView(small(S.t("Same", "Совпадает"), v -> LinkService.answerPairing(true)));
        answers.addView(small(S.t("Different", "Не совпадает"), v -> LinkService.answerPairing(false)));
        answersRow = answers;
        pairCard.addView(answers);
        waitView = label(S.t("Now confirm on the computer…", "Теперь подтвердите на компьютере…"), 15, MUTED, false);
        waitView.setGravity(Gravity.CENTER);
        waitView.setVisibility(View.GONE);
        pairCard.addView(waitView);
        page.addView(pairCard);

        pairedCard = card();
        pairedCard.addView(button(S.t("Forget this computer", "Забыть этот компьютер"), false, v -> new AlertDialog.Builder(this)
                .setMessage(S.t("Forget this computer? You will have to pair again.", "Забыть этот компьютер? Придётся подключать заново."))
                .setPositiveButton(S.t("Forget", "Забыть"), (d, w) -> LinkService.forget()).setNegativeButton(S.t("Cancel", "Отмена"), null).show()));
        page.addView(pairedCard);

        // ---- the remote ----
        remote = card();
        remote.addView(label(S.t("Remote", "Пульт"), 17, TEXT, true));
        TouchPad pad2 = new TouchPad(this);
        LinearLayout.LayoutParams tp = new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, (int) dp(190));
        tp.setMargins(0, (int) dp(8), 0, (int) dp(6));
        remote.addView(pad2, tp);
        LinearLayout media = row();
        media.addView(small("⏮", v -> key("prev")));
        media.addView(small("⏯", v -> key("playpause")));
        media.addView(small("⏭", v -> key("next")));
        media.addView(small("🔉", v -> key("voldown")));
        media.addView(small("🔇", v -> key("mute")));
        media.addView(small("🔊", v -> key("volup")));
        remote.addView(media);
        LinearLayout keys = row();
        keys.addView(small("⏎", v -> typeKey("enter")));
        keys.addView(small("⌫", v -> typeKey("backspace")));
        keys.addView(small("Esc", v -> typeKey("esc")));
        keys.addView(small("Tab", v -> typeKey("tab")));
        keys.addView(small("←", v -> typeKey("left")));
        keys.addView(small("↑", v -> typeKey("up")));
        keys.addView(small("↓", v -> typeKey("down")));
        keys.addView(small("→", v -> typeKey("right")));
        remote.addView(keys);
        final EditText typed = field(S.t("Type on the computer", "Печатать на компьютере"));
        remote.addView(typed);
        remote.addView(button(S.t("Type", "Напечатать"), false, v -> {
            String t = typed.getText().toString();
            if (t.isEmpty()) { Toast.makeText(this, S.t("Type something first", "Сначала введите текст"), Toast.LENGTH_SHORT).show(); return; }
            if (LinkService.send(Link.TYPE_TEXT, new Link.Writer().str(t).toBytes())) typed.setText("");
        }));
        final EditText url = field(S.t("Link to open on the computer", "Ссылка, чтобы открыть на компьютере"));
        url.setInputType(InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_VARIATION_URI);
        remote.addView(url);
        remote.addView(button(S.t("Open on the computer", "Открыть на компьютере"), false, v -> {
            String u = url.getText().toString().trim();
            if (u.isEmpty()) { Toast.makeText(this, S.t("Paste a link first", "Сначала вставьте ссылку"), Toast.LENGTH_SHORT).show(); return; }
            if (!u.startsWith("http://") && !u.startsWith("https://")) u = "https://" + u;
            if (LinkService.send(Link.OPEN_URL, new Link.Writer().str(u).toBytes())) url.setText("");
        }));
        remote.addView(button(S.t("Programs on the computer", "Программы на компьютере"), false, v -> LinkService.requestApps()));
        LinearLayout power = row();
        power.addView(small(S.t("Lock", "Блокировка"), v -> key("lock")));
        power.addView(small(S.t("Sleep", "Сон"), v -> new AlertDialog.Builder(this)
                .setMessage(S.t("Put the computer to sleep?", "Перевести компьютер в сон?"))
                .setPositiveButton(S.t("Sleep", "Сон"), (d, w) -> key("sleep")).setNegativeButton(S.t("Cancel", "Отмена"), null).show()));
        remote.addView(power);
        page.addView(remote);

        // ---- files and clipboard ----
        LinearLayout share = card();
        share.addView(label(S.t("Send to the computer", "Отправить на компьютер"), 17, TEXT, true));
        share.addView(button(S.t("Send files", "Отправить файлы"), false, v -> {
            if (!LinkService.connected()) { Toast.makeText(this, S.t("Not connected to the computer", "Нет связи с компьютером"), Toast.LENGTH_SHORT).show(); return; }
            Intent i = new Intent(Intent.ACTION_OPEN_DOCUMENT);
            i.addCategory(Intent.CATEGORY_OPENABLE);
            i.setType("*/*");
            i.putExtra(Intent.EXTRA_ALLOW_MULTIPLE, true);
            startActivityForResult(i, PICK_FILES);
        }));
        share.addView(button(S.t("Send the phone's clipboard", "Отправить буфер обмена телефона"), false, v -> sendClipboard(true)));
        transferView = label("", 14, MUTED, false);
        share.addView(transferView);
        share.addView(label(S.t("You can also use Share → NotNow in any app: a link opens on the computer, text goes to its clipboard, files go to Downloads\\NotNow Phone.", "Ещё можно нажать «Поделиться → NotNow» в любом приложении: ссылка откроется на компьютере, текст попадёт в его буфер обмена, файлы — в Загрузки\\NotNow Phone."), 13, MUTED, false));
        page.addView(share);

        // ---- options ----
        LinearLayout options = card();
        options.addView(label(S.t("Options", "Настройки"), 17, TEXT, true));
        options.addView(toggle(S.t("Shared clipboard (the computer's text arrives here; yours is sent when you open the app)", "Общий буфер обмена (текст компьютера приходит сюда; ваш отправляется, когда вы открываете приложение)"), prefs.shareClipboard(), "clip"));
        options.addView(toggle(S.t("Show phone notifications on the computer", "Показывать уведомления телефона на компьютере"), prefs.mirrorNotifications(), "notify"));
        notifyState = label("", 13, MUTED, false);
        options.addView(notifyState);
        options.addView(button(S.t("Allow reading notifications", "Разрешить чтение уведомлений"), false, v -> startActivity(new Intent(Settings.ACTION_NOTIFICATION_LISTENER_SETTINGS))));
        options.addView(toggle(S.t("Connect after the phone restarts", "Подключаться после перезагрузки телефона"), prefs.autoStart(), "auto"));
        page.addView(options);
        logView = label("", 11, MUTED, false);
        logView.setTextIsSelectable(true);
        logView.setTypeface(Typeface.MONOSPACE);
        logView.setPadding(0, (int) dp(14), 0, 0);
        page.addView(logView);
        page.addView(label(S.t("Everything stays between your phone and your computer on the same network, encrypted. Nothing goes to the internet.", "Всё остаётся между вашим телефоном и компьютером в одной сети и шифруется. В интернет ничего не уходит."), 13, MUTED, false));

        handler.post(poll);
    }

    private final Runnable poll = new Runnable() {
        @Override public void run() {
            refresh();
            handler.postDelayed(this, 400);
        }
    };

    @Override protected void onDestroy() {
        handler.removeCallbacks(poll);
        super.onDestroy();
    }

    @Override public void onWindowFocusChanged(boolean hasFocus) {
        super.onWindowFocusChanged(hasFocus);
        if (hasFocus && prefs.shareClipboard() && LinkService.connected()) sendClipboard(false);
    }

    private void key(String name) { if (!LinkService.send(Link.KEY, new Link.Writer().str(name).toBytes())) offline(); }
    private void typeKey(String name) { if (!LinkService.send(Link.TYPE_KEY, new Link.Writer().str(name).toBytes())) offline(); }
    private void offline() { Toast.makeText(this, S.t("Not connected to the computer", "Нет связи с компьютером"), Toast.LENGTH_SHORT).show(); }

    private void sendClipboard(boolean announce) {
        ClipboardManager cm = (ClipboardManager) getSystemService(CLIPBOARD_SERVICE);
        String text = null;
        try {
            ClipData d = cm.getPrimaryClip();
            if (d != null && d.getItemCount() > 0 && d.getItemAt(0).getText() != null) text = d.getItemAt(0).getText().toString();
        } catch (Exception ignored) {
        }
        if (text == null || text.isEmpty()) {
            if (announce) Toast.makeText(this, S.t("The clipboard has no text", "В буфере обмена нет текста"), Toast.LENGTH_SHORT).show();
            return;
        }
        if (!announce && text.equals(LinkService.lastClipboard)) return;
        if (!LinkService.connected()) { if (announce) offline(); return; }
        LinkService.sendClipboardText(text);
        if (announce) Toast.makeText(this, S.t("Sent", "Отправлено"), Toast.LENGTH_SHORT).show();
    }

    private void find() {
        if (searching) return;
        searching = true;
        findButton.setText(S.t("Searching…", "Поиск…"));
        found.removeAllViews();
        new Thread(() -> {
            final List<String[]> list = Link.discover(2500);
            runOnUiThread(() -> {
                searching = false;
                findButton.setText(S.t("Find computer", "Найти компьютер"));
                found.removeAllViews();
                if (list.isEmpty()) {
                    found.addView(label(S.t("No computer found. Check that both are on the same Wi-Fi and the PC shows “Connect a phone”, or type its address.", "Компьютер не найден. Проверьте, что оба в одной Wi-Fi сети и на ПК открыто «Подключить телефон», или введите его адрес."), 14, MUTED, false));
                    return;
                }
                for (final String[] f : list)
                    found.addView(button(f[2] + "  (" + f[0] + ")", true, v -> LinkService.pairWith(f[0], Integer.parseInt(f[1]))));
            });
        }, "notnow-find").start();
    }

    private boolean notificationAccess() {
        String enabled = Settings.Secure.getString(getContentResolver(), "enabled_notification_listeners");
        return enabled != null && enabled.contains(getPackageName());
    }

    private void refresh() {
        LinkService.Status s = LinkService.status;
        boolean paired = prefs.paired();
        String text;
        switch (s) {
            case CONNECTED: text = S.t("Connected to ", "Подключено к ") + LinkService.pcName; status.setTextColor(GOOD); break;
            case PAIRING: text = S.t("Pairing…", "Подключение…"); status.setTextColor(MUTED); break;
            case SEARCHING: text = S.t("Looking for ", "Поиск компьютера ") + prefs.pcName() + "…"; status.setTextColor(MUTED); break;
            case CONNECTING: text = S.t("Connecting…", "Соединение…"); status.setTextColor(MUTED); break;
            default: text = paired ? S.t("Waiting for the computer", "Ожидание компьютера") : S.t("No computer yet", "Компьютер ещё не подключён"); status.setTextColor(MUTED);
        }
        status.setText(text);
        boolean pairing = s == LinkService.Status.PAIRING && !LinkService.pairNumber.isEmpty();
        findCard.setVisibility(!paired && !pairing ? View.VISIBLE : View.GONE);
        pairCard.setVisibility(pairing ? View.VISIBLE : View.GONE);
        pairedCard.setVisibility(paired && !pairing ? View.VISIBLE : View.GONE);
        remote.setVisibility(s == LinkService.Status.CONNECTED ? View.VISIBLE : View.GONE);
        answersRow.setVisibility(LinkService.answered ? View.GONE : View.VISIBLE);
        waitView.setVisibility(LinkService.answered ? View.VISIBLE : View.GONE);
        logView.setText(S.t("Log:\n", "Журнал:\n") + Diag.text());
        if (pairing) {
            String n = LinkService.pairNumber;
            numberView.setText(n.length() == 6 ? n.substring(0, 3) + " " + n.substring(3) : n);
        }
        String p = LinkService.problem;
        problem.setText(p == null ? "" : p);
        transferView.setText(LinkService.transfer);
        notifyState.setText(notificationAccess() ? S.t("Notification access: allowed", "Доступ к уведомлениям: разрешён") : S.t("Notification access: not allowed yet (Android asks you in its settings)", "Доступ к уведомлениям: не разрешён (Android спросит в своих настройках)"));
        if (LinkService.appsVersion != shownApps) {
            shownApps = LinkService.appsVersion;
            showApps();
        }
    }

    private void showApps() {
        final List<String> names = new ArrayList<String>(LinkService.apps);
        if (names.isEmpty()) {
            Toast.makeText(this, S.t("No programs are set up on the computer (add them in NotNow's launcher)", "На компьютере нет программ для запуска (добавьте их в запуске NotNow)"), Toast.LENGTH_LONG).show();
            return;
        }
        new AlertDialog.Builder(this).setTitle(S.t("Start on the computer", "Запустить на компьютере"))
                .setItems(names.toArray(new String[0]), (d, i) -> LinkService.send(Link.LAUNCH, new Link.Writer().str(names.get(i)).toBytes())).show();
    }

    @Override protected void onActivityResult(int request, int result, Intent data) {
        super.onActivityResult(request, result, data);
        if (request != PICK_FILES || result != RESULT_OK || data == null) return;
        List<Uri> uris = new ArrayList<Uri>();
        if (data.getClipData() != null) for (int i = 0; i < data.getClipData().getItemCount(); ++i) uris.add(data.getClipData().getItemAt(i).getUri());
        else if (data.getData() != null) uris.add(data.getData());
        if (!uris.isEmpty()) LinkService.sendFiles(this, uris);
    }
}
