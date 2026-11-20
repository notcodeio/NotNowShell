package net.notnow.phone;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.RectF;
import android.view.View;

/** A small load meter for the status card: a label, the percentage and a bar that glides to the new value. */
final class Meter extends View {
    private final Paint text = new Paint(Paint.ANTI_ALIAS_FLAG), track = new Paint(Paint.ANTI_ALIAS_FLAG), bar = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final String label;
    private int percent = -1;
    private float shown = 0f; // the bar as drawn, 0..1: it moves toward `percent`
    private final float density;

    Meter(Context c, String label) {
        super(c);
        this.label = label;
        density = c.getResources().getDisplayMetrics().density;
        text.setTextSize(12 * c.getResources().getDisplayMetrics().scaledDensity);
        track.setColor(0xFF2A2F3B);
    }

    /** -1: not known (the bar stays empty and the number is a dash). */
    void set(int value) {
        if (value == percent) return;
        percent = value;
        invalidate();
    }

    @Override protected void onMeasure(int w, int h) {
        setMeasuredDimension(resolveSize(0, w), (int) (40 * density));
    }

    @Override protected void onDraw(Canvas canvas) {
        float goal = percent < 0 ? 0f : Math.min(100, percent) / 100f;
        boolean moving = Math.abs(goal - shown) > .004f;
        shown = moving ? shown + (goal - shown) * .25f : goal;
        float r = 3 * density, top = 24 * density, height = 7 * density, width = getWidth();
        text.setColor(0xFF8E95A6);
        text.setTextAlign(Paint.Align.LEFT);
        canvas.drawText(label, 0, 14 * density, text);
        text.setColor(0xFFE8EAF0);
        text.setTextAlign(Paint.Align.RIGHT);
        canvas.drawText(percent < 0 ? "–" : percent + "%", width, 14 * density, text);
        canvas.drawRoundRect(new RectF(0, top, width, top + height), r, r, track);
        bar.setColor(percent >= 90 ? 0xFFEB8C8C : percent >= 70 ? 0xFFE8B86B : 0xFF8AA4F0);
        if (shown > 0.005f) canvas.drawRoundRect(new RectF(0, top, Math.max(height, width * shown), top + height), r, r, bar);
        if (moving) postInvalidateOnAnimation();
    }
}
