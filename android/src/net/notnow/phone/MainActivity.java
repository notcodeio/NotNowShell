package net.notnow.phone;

import android.Manifest;
import android.app.Activity;
import android.app.Dialog;
import android.graphics.drawable.ColorDrawable;
import android.view.Window;
import android.view.WindowManager;
import android.content.ClipData;
import android.content.ClipboardManager;
import android.content.Intent;
import android.content.pm.PackageManager;
import android.graphics.Color;
import android.graphics.PorterDuff;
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
import android.widget.FrameLayout;
import android.widget.ImageView;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.Switch;
import android.widget.TextView;
import android.widget.Toast;
import java.util.ArrayList;
import java.util.List;

/**
 * The one screen. Not connected: find the computer and compare the number. Connected: three tabs under a header that shows who we are
 * connected to: Remote (touchpad, media, keyboard, programs), Send (files, clipboard, links) and More (options, forget, log).
 */
public final class MainActivity extends Activity {
    private static final int BG = 0xFF0E1015, CARD = 0xFF1A1D25, CARD2 = 0xFF222733, LINE = 0xFF262B36, TEXT = 0xFFE8EAF0, MUTED = 0xFF8E95A6,
            ACCENT = 0xFF8AA4F0, ON_ACCENT = 0xFF10131A, GOOD = 0xFF7BD88F, WARN = 0xFFE8B86B, BAD = 0xFFEB8C8C;
    private static final int PICK_FILES = 7;

    private Prefs prefs;
    private final Handler handler = new Handler(Looper.getMainLooper());
    private TextView title, pillText, problem, numberView, waitView, transferView, notifyState, computerName, recentView, offlineView;
    private View pillDot, tabBar;
    private ScrollView connectPage, pairPage, remotePage, sendPage, morePage;
    private LinearLayout found, answersRow, tabs[] = new LinearLayout[3];
    private ImageView tabIcons[] = new ImageView[3];
    private EditText hostField;
    private TextView findButton;
    private int tab = 0, shownApps = 0;
    private boolean searching = false;
    private LinearLayout wakeCard, statusCard;
    private Meter cpuMeter, memMeter, gpuMeter;
    private TextView batteryLine, nowLine;
    private long statusAskedAt = 0;
    private TextView wakeHint, wakeState;
    private long wakeSentAt = 0; // when "Turn on" was last sent; 0 once the computer answered

    /**
     * The one kind of pop-up of the app: a rounded card in the same style as the pages (title, optional text, optional body view, buttons
     * built like the page buttons). `yes` null = only a close button. The action runs after the dialog closes.
     */
    private Dialog sheet(String title, String message, View body, String yes, final Runnable onYes, String no) {
        final Dialog d = new Dialog(this);
        d.requestWindowFeature(Window.FEATURE_NO_TITLE);
        FrameLayout wrap = new FrameLayout(this);
        wrap.setPadding(px(20), px(20), px(20), px(20));
        LinearLayout c = column();
        c.setPadding(px(18), px(20), px(18), px(12));
        c.setBackground(rounded(CARD, 22));
        c.addView(text(title, 18, TEXT, true));
        if (message != null) {
            TextView m = text(message, 14, MUTED, false);
            m.setPadding(0, px(8), 0, 0);
            c.addView(m);
        }
        if (body != null) {
            LinearLayout.LayoutParams bp = wide(0, 10, 0, 0);
            c.addView(body, bp);
        }
        LinearLayout buttons = row();
        buttons.setPadding(0, px(8), 0, 0);
        TextView close = bigButton(no, false, v -> d.dismiss());
        close.setLayoutParams(new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f));
        ((LinearLayout.LayoutParams) close.getLayoutParams()).setMargins(0, px(6), yes != null ? px(5) : 0, px(4));
        buttons.addView(close);
        if (yes != null) {
            TextView ok = bigButton(yes, true, v -> { d.dismiss(); if (onYes != null) onYes.run(); });
            LinearLayout.LayoutParams op = new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f);
            op.setMargins(px(5), px(6), 0, px(4));
            ok.setLayoutParams(op);
            buttons.addView(ok);
        }
        c.addView(buttons);
        wrap.addView(c, new FrameLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT));
        d.setContentView(wrap);
        d.getWindow().setBackgroundDrawable(new ColorDrawable(0));
        d.getWindow().setLayout(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        d.getWindow().setSoftInputMode(WindowManager.LayoutParams.SOFT_INPUT_STATE_VISIBLE | WindowManager.LayoutParams.SOFT_INPUT_ADJUST_RESIZE);
        d.show();
        return d;
    }
    private float dp(float v) { return v * getResources().getDisplayMetrics().density; }
    private int px(float v) { return (int) dp(v); }

    // ---- feel: a short tick and a small press animation on every button (the Windows side has the same rule) ----
    /** Off when the phone's "animation scale" is 0 (the system switch for people who do not want movement). */
    private boolean animationsOn() {
        try {
            return Settings.Global.getFloat(getContentResolver(), Settings.Global.ANIMATOR_DURATION_SCALE, 1f) > 0f;
        } catch (Exception e) {
            return true;
        }
    }
    /** A light tick on the phone: only when the option is on (More). */
    void feel(View v) {
        if (prefs != null && prefs.haptic()) v.performHapticFeedback(android.view.HapticFeedbackConstants.VIRTUAL_KEY);
    }
    /** `v` shrinks a little while held and comes back (60 ms down, 120 ms up); the click gives the tick, then runs `l`. */
    @SuppressWarnings("ClickableViewAccessibility")
    private void on(final View v, final View.OnClickListener l) {
        v.setClickable(true);
        v.setOnTouchListener((view, e) -> {
            if (!animationsOn()) return false;
            switch (e.getActionMasked()) {
                case android.view.MotionEvent.ACTION_DOWN:
                    view.animate().scaleX(.96f).scaleY(.96f).alpha(.88f).setDuration(60).start();
                    break;
                case android.view.MotionEvent.ACTION_UP:
                case android.view.MotionEvent.ACTION_CANCEL:
                    view.animate().scaleX(1f).scaleY(1f).alpha(1f).setDuration(120).start();
                    break;
                default:
                    break;
            }
            return false;
        });
        v.setOnClickListener(view -> {
            feel(view);
            l.onClick(view);
        });
    }
    /** Shows or hides a page; a page that appears fades in and rises 10 dp (instantly without animations). */
    private void setPage(View page, boolean wanted) {
        if (!wanted) {
            if (page.getVisibility() != View.GONE) page.setVisibility(View.GONE);
            return;
        }
        if (page.getVisibility() == View.VISIBLE) return;
        page.setVisibility(View.VISIBLE);
        if (!animationsOn()) return;
        page.setAlpha(0f);
        page.setTranslationY(px(10));
        page.animate().alpha(1f).translationY(0f).setDuration(180).setInterpolator(new android.view.animation.DecelerateInterpolator()).start();
    }
    private android.animation.ObjectAnimator pulse;
    /** The state dot breathes while the app is looking for the computer. */
    private void pulseDot(boolean on) {
        if (on && pulse == null && animationsOn()) {
            pulse = android.animation.ObjectAnimator.ofFloat(pillDot, "alpha", 1f, .3f);
            pulse.setDuration(700);
            pulse.setRepeatMode(android.animation.ValueAnimator.REVERSE);
            pulse.setRepeatCount(android.animation.ValueAnimator.INFINITE);
            pulse.start();
        } else if (!on && pulse != null) {
            pulse.cancel();
            pulse = null;
            pillDot.setAlpha(1f);
        }
    }

    // ---- small building blocks ----
    private GradientDrawable rounded(int color, float radius) {
        GradientDrawable g = new GradientDrawable();
        g.setColor(color);
        g.setCornerRadius(dp(radius));
        return g;
    }
    private TextView text(String s, float size, int color, boolean bold) {
        TextView t = new TextView(this);
        t.setText(s);
        t.setTextSize(size);
        t.setTextColor(color);
        if (bold) t.setTypeface(Typeface.DEFAULT_BOLD);
        return t;
    }
    private ImageView icon(int res, float size, int color) {
        ImageView v = new ImageView(this);
        v.setImageResource(res);
        v.setColorFilter(color, PorterDuff.Mode.SRC_IN);
        v.setLayoutParams(new LinearLayout.LayoutParams(px(size), px(size)));
        return v;
    }
    private LinearLayout column() {
        LinearLayout l = new LinearLayout(this);
        l.setOrientation(LinearLayout.VERTICAL);
        return l;
    }
    private LinearLayout card() {
        LinearLayout l = column();
        l.setPadding(px(14), px(14), px(14), px(14));
        l.setBackground(rounded(CARD, 16));
        l.setLayoutParams(wide(0, 0, 0, 10));
        return l;
    }
    private LinearLayout.LayoutParams wide(int l, int t, int r, int b) {
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        lp.setMargins(px(l), px(t), px(r), px(b));
        return lp;
    }
    private ScrollView page(LinearLayout inner) {
        ScrollView s = new ScrollView(this);
        s.setFillViewport(true);
        s.setVerticalScrollBarEnabled(false);
        inner.setPadding(px(16), px(8), px(16), px(16));
        s.addView(inner, new ViewGroup.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT));
        s.setVisibility(View.GONE);
        return s;
    }
    private TextView bigButton(String label, boolean primary, View.OnClickListener click) {
        TextView b = text(label, 15, primary ? ON_ACCENT : TEXT, true);
        b.setGravity(Gravity.CENTER);
        b.setBackground(rounded(primary ? ACCENT : CARD2, 16));
        on(b, click);
        b.setLayoutParams(wide(0, 6, 0, 4));
        b.setMinHeight(px(52));
        return b;
    }
    /** A round-cornered square with an icon, for the media rows; `weight` buttons share a row. */
    private View iconButton(int res, boolean main, View.OnClickListener click) {
        FrameLayout f = new FrameLayout(this);
        f.setBackground(rounded(main ? ACCENT : CARD2, 14));
        ImageView i = icon(res, 24, main ? ON_ACCENT : 0xFFC9D1E6);
        FrameLayout.LayoutParams lp = new FrameLayout.LayoutParams(px(24), px(24), Gravity.CENTER);
        f.addView(i, lp);
        on(f, click);
        LinearLayout.LayoutParams rp = new LinearLayout.LayoutParams(0, px(50), 1f);
        rp.setMargins(px(3), px(3), px(3), px(3));
        f.setLayoutParams(rp);
        return f;
    }
    private LinearLayout row() {
        LinearLayout r = new LinearLayout(this);
        r.setOrientation(LinearLayout.HORIZONTAL);
        r.setLayoutParams(wide(0, 0, 0, 0));
        return r;
    }
    /** A tile with an icon over a label (the remote's grid). */
    private View tile(int res, String label, View.OnClickListener click) {
        LinearLayout t = column();
        t.setPadding(px(12), px(12), px(12), px(12));
        t.setBackground(rounded(CARD, 14));
        t.addView(icon(res, 22, ACCENT));
        TextView l = text(label, 13, TEXT, false);
        l.setPadding(0, px(6), 0, 0);
        t.addView(l);
        on(t, click);
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f);
        lp.setMargins(px(3), px(3), px(3), px(3));
        t.setLayoutParams(lp);
        return t;
    }
    /** A card row: icon, title, a line under it, a chevron. */
    private View listRow(int res, String head, String sub, View.OnClickListener click) {
        LinearLayout r = row();
        r.setGravity(Gravity.CENTER_VERTICAL);
        r.setPadding(px(14), px(12), px(12), px(12));
        r.setBackground(rounded(CARD, 16));
        r.setLayoutParams(wide(0, 0, 0, 10));
        r.addView(icon(res, 22, ACCENT));
        LinearLayout words = column();
        words.setPadding(px(12), 0, px(8), 0);
        words.addView(text(head, 15, TEXT, false));
        if (sub != null) words.addView(text(sub, 12, MUTED, false));
        LinearLayout.LayoutParams wp = new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f);
        r.addView(words, wp);
        r.addView(icon(R.drawable.ic_chevron, 20, 0xFF5B6273));
        on(r, click);
        return r;
    }
    private Switch toggle(String label, boolean on, final String key) {
        Switch s = new Switch(this);
        s.setText(label);
        s.setTextColor(TEXT);
        s.setTextSize(15);
        s.setChecked(on);
        s.setPadding(0, px(10), 0, px(10));
        s.setThumbTintList(new android.content.res.ColorStateList(new int[][] {{android.R.attr.state_checked}, {}}, new int[] {ACCENT, 0xFF8E95A6}));
        s.setTrackTintList(new android.content.res.ColorStateList(new int[][] {{android.R.attr.state_checked}, {}}, new int[] {0x668AA4F0, 0xFF2A2F3B}));
        s.setOnCheckedChangeListener((v, checked) -> prefs.set(key, checked));
        return s;
    }
    private EditText field(String hint) {
        EditText e = new EditText(this);
        e.setHint(hint);
        e.setHintTextColor(MUTED);
        e.setTextColor(TEXT);
        e.setSingleLine(true);
        e.setTextSize(15);
        e.setBackground(rounded(CARD2, 12));
        e.setPadding(px(14), px(12), px(14), px(12));
        e.setLayoutParams(wide(0, 8, 0, 4));
        return e;
    }

    @Override protected void onCreate(Bundle b) {
        super.onCreate(b);
        prefs = new Prefs(this);
        getWindow().setStatusBarColor(BG);
        getWindow().setNavigationBarColor(BG);
        if (Build.VERSION.SDK_INT >= 33 && checkSelfPermission(Manifest.permission.POST_NOTIFICATIONS) != PackageManager.PERMISSION_GRANTED)
            requestPermissions(new String[] {Manifest.permission.POST_NOTIFICATIONS}, 1);
        LinkService.start(this);

        LinearLayout root = column();
        root.setBackgroundColor(BG);
        setContentView(root);

        // ---- header: title and the state pill ----
        LinearLayout header = row();
        header.setGravity(Gravity.CENTER_VERTICAL);
        header.setPadding(px(20), px(36), px(16), px(6));
        title = text("NotNow", 22, TEXT, true);
        header.addView(title, new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f));
        LinearLayout pill = row();
        pill.setGravity(Gravity.CENTER_VERTICAL);
        pill.setPadding(px(10), px(5), px(12), px(5));
        pill.setBackground(rounded(0xFF1D222C, 99));
        pillDot = new View(this);
        pillDot.setLayoutParams(new LinearLayout.LayoutParams(px(8), px(8)));
        pill.addView(pillDot);
        pillText = text("", 12, MUTED, false);
        pillText.setPadding(px(7), 0, 0, 0);
        pill.addView(pillText);
        header.addView(pill, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT));
        root.addView(header);

        FrameLayout content = new FrameLayout(this);
        root.addView(content, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, 0, 1f));
        buildConnect(content);
        buildPair(content);
        buildRemote(content);
        buildSend(content);
        buildMore(content);
        buildTabs(root);
        handler.post(poll);
    }

    // ---- not connected: find the computer ----
    private void buildConnect(FrameLayout content) {
        LinearLayout p = column();
        LinearLayout hero = card();
        hero.setGravity(Gravity.CENTER_HORIZONTAL);
        hero.setPadding(px(16), px(22), px(16), px(20));
        LinearLayout pair = row();
        pair.setGravity(Gravity.CENTER);
        pair.addView(icon(R.drawable.ic_phone, 40, ACCENT));
        View dots = text("• • •", 18, 0xFF5B6273, false);
        ((TextView) dots).setPadding(px(14), 0, px(14), 0);
        pair.addView(dots);
        pair.addView(icon(R.drawable.ic_desktop, 40, ACCENT));
        hero.addView(pair, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT));
        TextView h = text(S.t("Connect to your computer", "Свяжите с компьютером"), 18, TEXT, true);
        h.setGravity(Gravity.CENTER);
        h.setPadding(0, px(14), 0, px(4));
        hero.addView(h);
        TextView steps = text(S.t("1. On the computer open NotNow → Phone → Connect a phone.\n2. Tap the button below and choose your computer.\n3. Compare the number on both screens.",
                "1. На компьютере откройте NotNow → Телефон → Подключить.\n2. Нажмите кнопку ниже и выберите свой компьютер.\n3. Сравните число на обоих экранах."), 13, MUTED, false);
        steps.setLineSpacing(0, 1.15f);
        hero.addView(steps);
        p.addView(hero);
        findButton = bigButton(S.t("Find computer", "Найти компьютер"), true, v -> find());
        p.addView(findButton);
        found = column();
        p.addView(found);
        LinearLayout manual = card();
        manual.addView(text(S.t("Or type the computer's address", "Или введите адрес компьютера"), 13, MUTED, false));
        hostField = field("192.168.1.20");
        hostField.setInputType(InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_VARIATION_URI);
        manual.addView(hostField);
        manual.addView(bigButton(S.t("Connect by address", "Подключиться по адресу"), false, v -> {
            String host = hostField.getText().toString().trim();
            if (host.isEmpty()) { Toast.makeText(this, S.t("Type the address first", "Сначала введите адрес"), Toast.LENGTH_SHORT).show(); return; }
            LinkService.pairWith(host, Link.TCP_PORT);
        }));
        p.addView(manual);
        problem = text("", 13, BAD, false);
        p.addView(problem);
        connectPage = page(p);
        content.addView(connectPage);
    }

    // ---- pairing: the number ----
    private void buildPair(FrameLayout content) {
        LinearLayout p = column();
        LinearLayout c = card();
        c.setPadding(px(16), px(22), px(16), px(18));
        TextView q = text(S.t("Is this the same number as on the computer?", "Это то же число, что на компьютере?"), 16, TEXT, true);
        q.setGravity(Gravity.CENTER);
        c.addView(q);
        numberView = text("", 44, TEXT, true);
        numberView.setGravity(Gravity.CENTER);
        numberView.setLetterSpacing(0.08f);
        numberView.setPadding(0, px(16), 0, px(16));
        c.addView(numberView);
        answersRow = row();
        TextView same = bigButton(S.t("Same", "Совпадает"), true, v -> LinkService.answerPairing(true));
        TextView diff = bigButton(S.t("Different", "Не совпадает"), false, v -> LinkService.answerPairing(false));
        LinearLayout.LayoutParams l1 = new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f), l2 = new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f);
        l1.setMargins(0, px(6), px(5), 0);
        l2.setMargins(px(5), px(6), 0, 0);
        same.setLayoutParams(l1);
        diff.setLayoutParams(l2);
        answersRow.addView(same);
        answersRow.addView(diff);
        c.addView(answersRow);
        waitView = text(S.t("Now confirm on the computer…", "Теперь подтвердите на компьютере…"), 15, MUTED, false);
        waitView.setGravity(Gravity.CENTER);
        waitView.setVisibility(View.GONE);
        c.addView(waitView);
        p.addView(c);
        TextView hint = text(S.t("If the numbers differ, tap “Different”: someone else may be on the network.", "Если числа разные, нажмите «Не совпадает»: в сети может быть кто-то лишний."), 12, MUTED, false);
        hint.setGravity(Gravity.CENTER);
        p.addView(hint);
        pairPage = page(p);
        content.addView(pairPage);
    }

    // ---- tab 1: remote ----
    private void buildRemote(FrameLayout content) {
        LinearLayout p = column();
        offlineView = text("", 13, WARN, false);
        offlineView.setPadding(px(4), 0, 0, px(8));
        p.addView(offlineView);
        // How the computer is doing: load, battery and what plays (asked every few seconds while this page is open).
        statusCard = card();
        LinearLayout meters = row();
        cpuMeter = new Meter(this, S.t("Processor", "Процессор"));
        memMeter = new Meter(this, S.t("Memory", "Память"));
        gpuMeter = new Meter(this, S.t("Graphics", "Видеокарта"));
        for (Meter m : new Meter[] {cpuMeter, memMeter, gpuMeter}) {
            LinearLayout.LayoutParams mp = new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f);
            mp.setMargins(px(4), 0, px(4), 0);
            meters.addView(m, mp);
        }
        statusCard.addView(meters);
        batteryLine = text("", 13, MUTED, false);
        batteryLine.setPadding(px(4), px(8), 0, 0);
        statusCard.addView(batteryLine);
        nowLine = text("", 14, TEXT, false);
        nowLine.setPadding(px(4), px(6), px(4), 0);
        nowLine.setSingleLine(true);
        nowLine.setEllipsize(android.text.TextUtils.TruncateAt.END);
        statusCard.addView(nowLine);
        statusCard.setVisibility(View.GONE);
        p.addView(statusCard);
        // The computer is off or asleep: switch it on over the home network (Wake-on-LAN).
        wakeCard = card();
        wakeCard.addView(text(S.t("Computer is off?", "Компьютер выключен?"), 15, TEXT, true));
        wakeHint = text("", 12, MUTED, false);
        wakeHint.setPadding(0, px(2), 0, px(4));
        wakeCard.addView(wakeHint);
        wakeCard.addView(bigButton(S.t("Turn on the computer", "Включить компьютер"), true, v -> wakeNow()));
        wakeState = text("", 13, MUTED, false);
        wakeCard.addView(wakeState);
        wakeCard.setVisibility(View.GONE);
        p.addView(wakeCard);
        TouchPad pad = new TouchPad(this);
        LinearLayout.LayoutParams tp = wide(0, 0, 0, 8);
        tp.height = px(200);
        p.addView(pad, tp);
        LinearLayout media = row();
        media.addView(iconButton(R.drawable.ic_prev, false, v -> key("prev")));
        media.addView(iconButton(R.drawable.ic_play, true, v -> key("playpause")));
        media.addView(iconButton(R.drawable.ic_next, false, v -> key("next")));
        p.addView(media);
        LinearLayout vol = row();
        vol.addView(iconButton(R.drawable.ic_vol_down, false, v -> key("voldown")));
        vol.addView(iconButton(R.drawable.ic_vol_off, false, v -> key("mute")));
        vol.addView(iconButton(R.drawable.ic_vol_up, false, v -> key("volup")));
        p.addView(vol);
        LinearLayout r1 = row();
        r1.setPadding(0, px(6), 0, 0);
        r1.addView(tile(R.drawable.ic_keyboard, S.t("Keyboard", "Клавиатура"), v -> keyboardDialog()));
        r1.addView(tile(R.drawable.ic_apps, S.t("Programs", "Программы"), v -> LinkService.requestApps()));
        p.addView(r1);
        LinearLayout r2 = row();
        r2.addView(tile(R.drawable.ic_link, S.t("Link", "Ссылка"), v -> linkDialog()));
        r2.addView(tile(R.drawable.ic_lock, S.t("Lock", "Блокировка"), v -> key("lock")));
        p.addView(r2);
        LinearLayout r3 = row();
        r3.addView(tile(R.drawable.ic_sleep, S.t("Sleep", "Сон"), v -> sheet(S.t("Sleep", "Сон"), S.t("Put the computer to sleep?", "Перевести компьютер в сон?"), null,
                S.t("Sleep", "Сон"), () -> key("sleep"), S.t("Cancel", "Отмена"))));
        r3.addView(tile(R.drawable.ic_power, S.t("Power", "Питание"), v -> powerSheet()));
        p.addView(r3);
        remotePage = page(p);
        content.addView(remotePage);
    }

    // ---- tab 2: send ----
    private void buildSend(FrameLayout content) {
        LinearLayout p = column();
        LinearLayout drop = card();
        drop.setGravity(Gravity.CENTER_HORIZONTAL);
        drop.setPadding(px(16), px(24), px(16), px(22));
        GradientDrawable dash = rounded(CARD, 16);
        dash.setStroke(px(1), 0xFF3A4050, dp(6), dp(5));
        drop.setBackground(dash);
        drop.addView(icon(R.drawable.ic_upload, 34, ACCENT));
        TextView dh = text(S.t("Choose files", "Выбрать файлы"), 17, TEXT, true);
        dh.setGravity(Gravity.CENTER_HORIZONTAL);
        dh.setPadding(0, px(8), 0, px(2));
        drop.addView(dh);
        TextView dd = text(S.t("They arrive in Downloads on the computer", "Придут в «Загрузки» на компьютере"), 12, MUTED, false);
        dd.setGravity(Gravity.CENTER);
        drop.addView(dd);
        on(drop, v -> {
            if (!LinkService.connected()) { offline(); return; }
            Intent i = new Intent(Intent.ACTION_OPEN_DOCUMENT);
            i.addCategory(Intent.CATEGORY_OPENABLE);
            i.setType("*/*");
            i.putExtra(Intent.EXTRA_ALLOW_MULTIPLE, true);
            startActivityForResult(i, PICK_FILES);
        });
        p.addView(drop);
        p.addView(listRow(R.drawable.ic_clipboard, S.t("Clipboard", "Буфер обмена"), S.t("Send the phone's text to the computer", "Отправить текст телефона на компьютер"), v -> sendClipboard(true)));
        p.addView(listRow(R.drawable.ic_link, S.t("Open a link on the computer", "Открыть ссылку на компьютере"), S.t("Paste an address", "Вставьте адрес"), v -> linkDialog()));
        transferView = text("", 13, MUTED, false);
        transferView.setPadding(px(4), 0, 0, px(4));
        p.addView(transferView);
        recentView = text("", 12, MUTED, false);
        recentView.setPadding(px(4), px(4), 0, 0);
        p.addView(recentView);
        TextView share = text(S.t("You can also tap Share → NotNow in any app: a link opens on the computer, text goes to its clipboard, files go to Downloads.", "Ещё можно нажать «Поделиться → NotNow» в любом приложении: ссылка откроется на компьютере, текст попадёт в его буфер обмена, файлы — в «Загрузки»."), 12, MUTED, false);
        share.setPadding(px(4), px(14), px(4), 0);
        p.addView(share);
        sendPage = page(p);
        content.addView(sendPage);
    }

    // ---- tab 3: more ----
    private void buildMore(FrameLayout content) {
        LinearLayout p = column();
        LinearLayout comp = card();
        LinearLayout compRow = row();
        compRow.setGravity(Gravity.CENTER_VERTICAL);
        compRow.addView(icon(R.drawable.ic_desktop, 26, ACCENT));
        LinearLayout words = column();
        words.setPadding(px(12), 0, 0, 0);
        computerName = text("", 16, TEXT, true);
        words.addView(computerName);
        words.addView(text(S.t("Paired computer", "Подключённый компьютер"), 12, MUTED, false));
        compRow.addView(words);
        comp.addView(compRow);
        comp.addView(bigButton(S.t("Forget this computer", "Забыть этот компьютер"), false, v -> sheet(S.t("Forget this computer", "Забыть этот компьютер"),
                S.t("You will have to pair again.", "Придётся подключать заново."), null, S.t("Forget", "Забыть"), () -> LinkService.forget(), S.t("Cancel", "Отмена"))));
        p.addView(comp);
        LinearLayout opts = card();
        opts.addView(toggle(S.t("Shared clipboard", "Общий буфер обмена"), prefs.shareClipboard(), "clip"));
        opts.addView(text(S.t("The computer's text arrives here; yours is sent when you open the app.", "Текст компьютера приходит сюда; ваш отправляется, когда вы открываете приложение."), 12, MUTED, false));
        opts.addView(toggle(S.t("Phone notifications on the computer", "Уведомления телефона на компьютере"), prefs.mirrorNotifications(), "notify"));
        notifyState = text("", 12, MUTED, false);
        opts.addView(notifyState);
        opts.addView(bigButton(S.t("Allow reading notifications", "Разрешить чтение уведомлений"), false, v -> startActivity(new Intent(Settings.ACTION_NOTIFICATION_LISTENER_SETTINGS))));
        opts.addView(toggle(S.t("Vibration on taps", "Вибрация при нажатиях"), prefs.haptic(), "haptic"));
        opts.addView(toggle(S.t("Connect after the phone restarts", "Подключаться после перезагрузки телефона"), prefs.autoStart(), "auto"));
        p.addView(opts);
        TextView safe = text(S.t("Everything stays between your phone and your computer on the same network, encrypted. Nothing goes to the internet.", "Всё остаётся между вашим телефоном и компьютером в одной сети и шифруется. В интернет ничего не уходит."), 12, MUTED, false);
        safe.setPadding(px(4), 0, px(4), px(10));
        p.addView(safe);
        morePage = page(p);
        content.addView(morePage);
    }

    // ---- the tab bar ----
    private void buildTabs(LinearLayout root) {
        LinearLayout bar = row();
        bar.setBackgroundColor(0xFF12151B);
        bar.setPadding(px(8), px(8), px(8), px(10));
        int[] icons = {R.drawable.ic_mouse, R.drawable.ic_send, R.drawable.ic_settings};
        String[] names = {S.t("Remote", "Пульт"), S.t("Send", "Отправить"), S.t("More", "Ещё")};
        for (int i = 0; i < 3; ++i) {
            final int index = i;
            LinearLayout t = column();
            t.setGravity(Gravity.CENTER_HORIZONTAL);
            t.setPadding(0, px(8), 0, px(8));
            t.setContentDescription(names[i]);
            tabIcons[i] = icon(icons[i], 26, MUTED);
            LinearLayout.LayoutParams ip = new LinearLayout.LayoutParams(px(26), px(26));
            ip.gravity = Gravity.CENTER_HORIZONTAL;
            tabIcons[i].setLayoutParams(ip);
            t.addView(tabIcons[i]);
            on(t, v -> { tab = index; refresh(); });
            tabs[i] = t;
            { LinearLayout.LayoutParams tl = new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f); tl.setMargins(px(6), 0, px(6), 0); bar.addView(t, tl); }
        }
        tabBar = bar;
        root.addView(bar);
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

    // ---- actions ----
    private void key(String name) { if (!LinkService.send(Link.KEY, new Link.Writer().str(name).toBytes())) offline(); }
    private void typeKey(String name) { if (!LinkService.send(Link.TYPE_KEY, new Link.Writer().str(name).toBytes())) offline(); }
    private void offline() { Toast.makeText(this, S.t("Not connected to the computer", "Нет связи с компьютером"), Toast.LENGTH_SHORT).show(); }

    /** Restart, shut down or sign out of the computer: each asks once more, so a stray tap cannot switch the computer off. */
    private void powerSheet() {
        final Dialog[] box = new Dialog[1];
        LinearLayout l = column();
        String[][] items = {{"restart", S.t("Restart", "Перезагрузить"), S.t("Restart the computer?", "Перезагрузить компьютер?")},
                {"shutdown", S.t("Shut down", "Выключить"), S.t("Shut the computer down? You can turn it on again with “Turn on the computer”.", "Выключить компьютер? Включить его снова можно кнопкой «Включить компьютер».")},
                {"logoff", S.t("Sign out", "Выйти из системы"), S.t("Sign out of Windows?", "Выйти из Windows?")}};
        for (final String[] it : items)
            l.addView(bigButton(it[1], false, v -> {
                box[0].dismiss();
                sheet(it[1], it[2], null, it[1], () -> key(it[0]), S.t("Cancel", "Отмена"));
            }));
        box[0] = sheet(S.t("Power", "Питание"), S.t("Programs with unsaved work can still stop this.", "Программы с несохранёнными данными могут не дать это сделать."), l, null, null, S.t("Close", "Закрыть"));
    }
    /** "Turn on the computer": the magic packet over the home network. */
    private void wakeNow() {
        java.util.List<byte[]> macs = prefs.wakeAddresses();
        if (macs.isEmpty()) {
            Toast.makeText(this, S.t("Connect once while the computer is on: it tells the phone how to wake it", "Подключитесь один раз при включённом компьютере: он сообщит телефону, как его будить"), Toast.LENGTH_LONG).show();
            return;
        }
        wakeState.setText(S.t("Sending…", "Отправка…"));
        Wake.send(this, macs, count -> runOnUiThread(() -> {
            if (count > 0) {
                wakeSentAt = System.currentTimeMillis();
                wakeState.setText(S.t("Signal sent. The computer needs up to a minute to start.", "Сигнал отправлен. Компьютеру нужна минута, чтобы включиться."));
            } else {
                wakeState.setText(S.t("Could not send: is the phone on the home Wi-Fi?", "Не удалось отправить: телефон в домашней сети Wi-Fi?"));
            }
        }));
    }

    private void keyboardDialog() {
        LinearLayout l = column();
        l.setPadding(px(20), px(12), px(20), 0);
        final EditText typed = field(S.t("Type on the computer", "Печатать на компьютере"));
        l.addView(typed);
        LinearLayout keys1 = row(), keys2 = row();
        String[][] first = {{"⏎", "enter"}, {"⌫", "backspace"}, {"Esc", "esc"}, {"Tab", "tab"}};
        String[][] second = {{"←", "left"}, {"↑", "up"}, {"↓", "down"}, {"→", "right"}};
        for (final String[] k : first) keys1.addView(smallKey(k[0], k[1]));
        for (final String[] k : second) keys2.addView(smallKey(k[0], k[1]));
        l.addView(keys1);
        l.addView(keys2);
        sheet(S.t("Keyboard", "Клавиатура"), null, l, S.t("Type", "Напечатать"), () -> {
            String t = typed.getText().toString();
            if (!t.isEmpty() && !LinkService.send(Link.TYPE_TEXT, new Link.Writer().str(t).toBytes())) offline();
        }, S.t("Close", "Закрыть"));
    }
    private View smallKey(String label, final String name) {
        TextView b = text(label, 15, TEXT, true);
        b.setGravity(Gravity.CENTER);
        b.setBackground(rounded(0xFF3A4050, 10));
        on(b, v -> typeKey(name));
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(0, px(44), 1f);
        lp.setMargins(px(3), px(6), px(3), 0);
        b.setLayoutParams(lp);
        return b;
    }
    private void linkDialog() {
        LinearLayout l = column();
        l.setPadding(px(20), px(12), px(20), 0);
        final EditText url = field("https://");
        url.setInputType(InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_VARIATION_URI);
        l.addView(url);
        sheet(S.t("Open on the computer", "Открыть на компьютере"), null, l, S.t("Open", "Открыть"), () -> {
            String u = url.getText().toString().trim();
            if (u.isEmpty()) return;
            if (!u.startsWith("http://") && !u.startsWith("https://")) u = "https://" + u;
            if (!LinkService.send(Link.OPEN_URL, new Link.Writer().str(u).toBytes())) offline();
        }, S.t("Cancel", "Отмена"));
    }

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
                    TextView none = text(S.t("No computer found. Check that both are on the same Wi-Fi and the PC shows “Connect a phone”, or type its address below.", "Компьютер не найден. Проверьте, что оба в одной Wi-Fi сети и на ПК открыто «Подключить телефон», или введите его адрес ниже."), 13, MUTED, false);
                    none.setPadding(px(4), px(4), px(4), px(10));
                    found.addView(none);
                    return;
                }
                for (final String[] f : list)
                    found.addView(listRow(R.drawable.ic_desktop, f[2], f[0], v -> LinkService.pairWith(f[0], Integer.parseInt(f[1]))));
            });
        }, "notnow-find").start();
    }

    private boolean notificationAccess() {
        String enabled = Settings.Secure.getString(getContentResolver(), "enabled_notification_listeners");
        return enabled != null && enabled.contains(getPackageName());
    }

    private void setPill(String label, int color) {
        pillText.setText(label);
        pillDot.setBackground(rounded(color, 8));
    }

    private void refresh() {
        LinkService.Status s = LinkService.status;
        boolean paired = prefs.paired();
        boolean pairing = s == LinkService.Status.PAIRING && !LinkService.pairNumber.isEmpty();
        boolean connected = s == LinkService.Status.CONNECTED;
        // the header
        if (connected) setPill(LinkService.pcName, GOOD);
        else if (pairing || s == LinkService.Status.PAIRING) setPill(S.t("Pairing…", "Подключение…"), WARN);
        else if (paired) setPill(s == LinkService.Status.SEARCHING ? S.t("Searching…", "Поиск…") : S.t("Waiting", "Ожидание"), WARN);
        else setPill(S.t("Not connected", "Не подключено"), 0xFF6E7585);
        pulseDot(!connected && (pairing || s == LinkService.Status.PAIRING || (paired && s != LinkService.Status.IDLE)));
        if (connected && wakeSentAt != 0) { // the computer answered after "Turn on": say so once
            wakeSentAt = 0;
            wakeState.setText("");
            Toast.makeText(this, S.t("The computer is on", "Компьютер включился"), Toast.LENGTH_SHORT).show();
            feel(pillDot);
        }
        // which page
        boolean showTabs = paired && !pairing;
        tabBar.setVisibility(showTabs ? View.VISIBLE : View.GONE);
        setPage(connectPage, !paired && !pairing);
        setPage(pairPage, pairing);
        setPage(remotePage, showTabs && tab == 0);
        setPage(sendPage, showTabs && tab == 1);
        setPage(morePage, showTabs && tab == 2);
        title.setText(!showTabs ? "NotNow" : tab == 0 ? S.t("Remote", "Пульт") : tab == 1 ? S.t("Send", "Отправить") : S.t("More", "Ещё"));
        for (int i = 0; i < 3; ++i) {
            int c = tab == i ? ACCENT : MUTED;
            tabIcons[i].setColorFilter(c, PorterDuff.Mode.SRC_IN);
            tabs[i].setBackground(tab == i ? rounded(CARD2, 16) : null);
        }
        // the number
        if (pairing) {
            String n = LinkService.pairNumber;
            numberView.setText(n.length() == 6 ? n.substring(0, 3) + " " + n.substring(3) : n);
        }
        answersRow.setVisibility(LinkService.answered ? View.GONE : View.VISIBLE);
        waitView.setVisibility(LinkService.answered ? View.VISIBLE : View.GONE);
        // texts
        String p = LinkService.problem;
        problem.setText(p == null ? "" : p);
        offlineView.setText(connected ? "" : S.t("No connection with the computer: the app is looking for it.", "Нет связи с компьютером: приложение ищет его."));
        offlineView.setVisibility(connected ? View.GONE : View.VISIBLE);
        wakeCard.setVisibility(connected || !paired ? View.GONE : View.VISIBLE);
        showStatus(connected);
        wakeHint.setText(prefs.wakeAddresses().isEmpty()
                ? S.t("To turn it on from here, connect once while it is on: it tells the phone how to wake it.", "Чтобы включать отсюда, подключитесь один раз при включённом компьютере: он сообщит телефону, как его будить.")
                : S.t("Works over the home network when the computer is on a cable.", "Работает в домашней сети, если компьютер подключён кабелем."));
        if (wakeSentAt != 0 && System.currentTimeMillis() - wakeSentAt > 150000)
            wakeState.setText(S.t("The computer did not answer. Check Wake-on-LAN in its BIOS and in the network card settings.", "Компьютер не ответил. Проверьте «Wake-on-LAN» в BIOS и в настройках сетевой карты."));
        transferView.setText(LinkService.transfer);
        StringBuilder recent = new StringBuilder();
        for (String line : LinkService.recent) recent.append(line).append('\n');
        recentView.setText(recent.length() > 0 ? S.t("Recent:\n", "Последние:\n") + recent : "");
        computerName.setText(prefs.pcName().isEmpty() ? "—" : prefs.pcName());
        notifyState.setText(notificationAccess() ? S.t("Notification access: allowed", "Доступ к уведомлениям: разрешён") : S.t("Notification access: not allowed yet (Android asks you in its settings)", "Доступ к уведомлениям: не разрешён (Android спросит в своих настройках)"));
        if (LinkService.iconsVersion != shownIcons) { // icons arrive after the list: the open list picks them up
            shownIcons = LinkService.iconsVersion;
            if (appsDialog != null && appsDialog.isShowing())
                for (java.util.Map.Entry<String, ImageView> e : appIconViews.entrySet()) setAppIcon(e.getValue(), e.getKey());
        }
        if (LinkService.appsVersion != shownApps) {
            shownApps = LinkService.appsVersion;
            showApps();
        }
    }

    /** The status card: filled from the last answer of the PC, asked again every 3 s while the Remote page is in front. */
    private void showStatus(boolean connected) {
        long now = System.currentTimeMillis();
        if (connected && tab == 0 && hasWindowFocus() && now - statusAskedAt > 3000) {
            statusAskedAt = now;
            LinkService.requestStatus();
        }
        LinkService.PcStatus s = LinkService.pcStatus;
        boolean show = connected && s != null && s.cpu >= 0 && now - s.at < 12000;
        if (statusCard.getVisibility() != (show ? View.VISIBLE : View.GONE)) {
            if (show && animationsOn()) {
                statusCard.setAlpha(0f);
                statusCard.setVisibility(View.VISIBLE);
                statusCard.animate().alpha(1f).setDuration(180).start();
            } else
                statusCard.setVisibility(show ? View.VISIBLE : View.GONE);
        }
        if (!show) return;
        cpuMeter.set(s.cpu);
        memMeter.set(s.memory);
        gpuMeter.set(s.gpu);
        if (s.battery >= 0) {
            batteryLine.setText(S.t("Computer battery: ", "Заряд компьютера: ") + s.battery + "%" + (s.charging ? S.t(" · charging", " · заряжается") : ""));
            batteryLine.setVisibility(View.VISIBLE);
        } else
            batteryLine.setVisibility(View.GONE);
        if (s.media > 0 && !(s.title.isEmpty() && s.artist.isEmpty())) {
            String who = s.artist.isEmpty() ? s.title : s.artist + " — " + s.title;
            nowLine.setText((s.media == 2 ? "▶  " : "❚❚  ") + who + (s.app.isEmpty() ? "" : "  ·  " + s.app));
            nowLine.setVisibility(View.VISIBLE);
        } else
            nowLine.setVisibility(View.GONE);
    }

    private void showApps() {
        final List<String> names = new ArrayList<String>(LinkService.apps);
        if (names.isEmpty()) {
            Toast.makeText(this, S.t("No programs chosen: tick them on the computer (NotNow → Phone → Programs on the phone)", "Программы не выбраны: отметьте их на компьютере (NotNow → Телефон → Программы на телефоне)"), Toast.LENGTH_LONG).show();
            return;
        }
        LinearLayout list = column();
        final Dialog[] box = new Dialog[1];
        appIconViews.clear();
        for (final String name : names) {
            LinearLayout r = row();
            r.setGravity(Gravity.CENTER_VERTICAL);
            r.setPadding(px(12), px(10), px(12), px(10));
            r.setBackground(rounded(CARD2, 14));
            r.setLayoutParams(wide(0, 0, 0, 6));
            ImageView ic = new ImageView(this);
            ic.setLayoutParams(new LinearLayout.LayoutParams(px(36), px(36)));
            setAppIcon(ic, name);
            appIconViews.put(name, ic);
            r.addView(ic);
            TextView t = text(name, 15, TEXT, false);
            t.setPadding(px(14), 0, px(4), 0);
            r.addView(t);
            on(r, v -> {
                box[0].dismiss();
                LinkService.send(Link.LAUNCH, new Link.Writer().str(name).toBytes());
            });
            list.addView(r);
        }
        appsDialog = null;
        ScrollView sv = new ScrollView(this);
        sv.setVerticalScrollBarEnabled(false);
        sv.addView(list);
        box[0] = sheet(S.t("Start on the computer", "Запустить на компьютере"), null, sv, null, null, S.t("Close", "Закрыть"));
        if (names.size() > 6) box[0].getWindow().setLayout(ViewGroup.LayoutParams.MATCH_PARENT, (int) (getResources().getDisplayMetrics().heightPixels * 0.75f));
        appsDialog = box[0];
    }
    private Dialog appsDialog;
    private final java.util.Map<String, ImageView> appIconViews = new java.util.HashMap<String, ImageView>();
    private int shownIcons = 0;
    /** The program's own icon when it has arrived from the computer, else a plain one. */
    private void setAppIcon(ImageView v, String name) {
        java.io.File f = LinkService.iconFile(name);
        android.graphics.Bitmap bmp = f != null && f.exists() ? android.graphics.BitmapFactory.decodeFile(f.getPath()) : null;
        if (bmp != null) {
            v.clearColorFilter();
            v.setImageBitmap(bmp);
        } else {
            v.setImageResource(R.drawable.ic_apps);
            v.setColorFilter(ACCENT, PorterDuff.Mode.SRC_IN);
        }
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
