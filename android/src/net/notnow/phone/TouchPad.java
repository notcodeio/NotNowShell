package net.notnow.phone;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.RectF;
import android.view.MotionEvent;
import android.view.View;

/**
 * The touchpad: one finger moves the pointer, a tap clicks, a tap with two fingers is a right click, two fingers moving scroll
 * (fingers up = the page goes down, as on the phone itself).
 */
final class TouchPad extends View {
    private static final float SPEED = 1.8f;
    private final Paint fill = new Paint(Paint.ANTI_ALIAS_FLAG), ink = new Paint(Paint.ANTI_ALIAS_FLAG), edge = new Paint(Paint.ANTI_ALIAS_FLAG);
    private float lastX, lastY, downX, downY, accX, accY, scrollAcc;
    private long downTime, lastSent;
    private boolean moved;
    private int maxPointers;

    TouchPad(Context c) {
        super(c);
        fill.setColor(0xFF1A1D25);
        edge.setColor(0xFF262B36);
        edge.setStyle(Paint.Style.STROKE);
        edge.setStrokeWidth(2);
        ink.setColor(0xFF6E7585);
        ink.setTextAlign(Paint.Align.CENTER);
        ink.setTextSize(14 * c.getResources().getDisplayMetrics().scaledDensity);
    }

    @Override protected void onDraw(Canvas canvas) {
        float r = 18 * getResources().getDisplayMetrics().density;
        canvas.drawRoundRect(new RectF(0, 0, getWidth(), getHeight()), r, r, fill);
        canvas.drawRoundRect(new RectF(1, 1, getWidth() - 1, getHeight() - 1), r, r, edge);
        canvas.drawText(S.t("Slide a finger here", "Проведите пальцем"), getWidth() / 2f, getHeight() / 2f, ink);
    }

    private float cx(MotionEvent e) { float s = 0; for (int i = 0; i < e.getPointerCount(); ++i) s += e.getX(i); return s / e.getPointerCount(); }
    private float cy(MotionEvent e) { float s = 0; for (int i = 0; i < e.getPointerCount(); ++i) s += e.getY(i); return s / e.getPointerCount(); }

    @Override public boolean onTouchEvent(MotionEvent e) {
        if (getParent() != null) getParent().requestDisallowInterceptTouchEvent(true);
        float density = getResources().getDisplayMetrics().density;
        switch (e.getActionMasked()) {
            case MotionEvent.ACTION_DOWN:
                downX = lastX = e.getX();
                downY = lastY = e.getY();
                downTime = System.currentTimeMillis();
                moved = false;
                maxPointers = 1;
                accX = accY = scrollAcc = 0;
                return true;
            case MotionEvent.ACTION_POINTER_DOWN:
                maxPointers = Math.max(maxPointers, e.getPointerCount());
                lastX = cx(e);
                lastY = cy(e);
                return true;
            case MotionEvent.ACTION_POINTER_UP:
                lastX = cx(e);
                lastY = cy(e);
                return true;
            case MotionEvent.ACTION_MOVE: {
                float x = cx(e), y = cy(e), dx = x - lastX, dy = y - lastY;
                lastX = x;
                lastY = y;
                if (Math.abs(x - downX) > 8 * density || Math.abs(y - downY) > 8 * density) moved = true;
                if (e.getPointerCount() >= 2) {
                    scrollAcc += dy;
                    int tenths = (int) (scrollAcc / (2.5f * density / 1.0f));
                    if (tenths != 0) {
                        scrollAcc -= tenths * 2.5f * density;
                        LinkService.send(Link.SCROLL, new Link.Writer().i32(tenths).toBytes());
                    }
                } else {
                    accX += dx * SPEED;
                    accY += dy * SPEED;
                    long now = System.currentTimeMillis();
                    int mx = (int) accX, my = (int) accY;
                    if ((mx != 0 || my != 0) && now - lastSent >= 12) {
                        accX -= mx;
                        accY -= my;
                        lastSent = now;
                        LinkService.send(Link.MOUSE, new Link.Writer().i32(mx).i32(my).toBytes());
                    }
                }
                return true;
            }
            case MotionEvent.ACTION_UP:
                if (!moved && System.currentTimeMillis() - downTime < 260) {
                    LinkService.send(Link.CLICK, new Link.Writer().u8(maxPointers >= 2 ? 1 : 0).u8(1).toBytes());
                    if (new Prefs(getContext()).haptic()) performHapticFeedback(android.view.HapticFeedbackConstants.VIRTUAL_KEY);
                    performClick();
                }
                return true;
            default:
                return true;
        }
    }

    @Override public boolean performClick() { return super.performClick(); }
}
