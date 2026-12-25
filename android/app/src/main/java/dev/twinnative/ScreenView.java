package dev.twinnative;

import android.content.Context;
import android.view.Display;
import android.view.HapticFeedbackConstants;
import android.view.MotionEvent;
import android.view.SurfaceHolder;
import android.view.SurfaceView;

/** One DS screen. The bottom one is touched. */
final class ScreenView extends SurfaceView implements SurfaceHolder.Callback {
    private int screen;
    private boolean ready;
    private final String size;
    private final boolean buzz;

    ScreenView(Context c, int screen, String size, boolean buzz) {
        super(c);
        this.screen = screen; this.size = size; this.buzz = buzz;
        getHolder().addCallback(this);
    }

    /** Shows the other screen here. Clear both views' screens first (show(-1)), then set them. */
    void show(int s) {
        if (ready && screen >= 0) Native.setSurface(screen, null, 60);
        screen = s;
        if (ready && screen >= 0) Native.setSurface(screen, getHolder().getSurface(), hz());
    }

    /** The fastest refresh this view's display can do; the system switches to it when asked (120 on the Thor's upper screen). */
    private int hz() {
        float best = 60;
        Display d = getDisplay();
        if (d != null) for (Display.Mode m : d.getSupportedModes()) best = Math.max(best, m.getRefreshRate());
        return Math.round(best);
    }

    @Override protected void onMeasure(int w, int h) {
        int[] s = fit(MeasureSpec.getSize(w), MeasureSpec.getSize(h), size);
        setMeasuredDimension(s[0], s[1]);
    }
    /** A screen's width and height in a space: "fit" at 4:3, "whole" a multiple of 256 by 192, "fill" all of it. */
    static int[] fit(int w, int h, String how) {
        if (how.equals("fill")) return new int[]{w, h};
        int k = Math.min(w / 256, h / 192);
        if (how.equals("whole") && k > 0) return new int[]{256 * k, 192 * k};
        int sw = Math.min(w, h * 4 / 3);
        return new int[]{sw, sw * 3 / 4};
    }

    @Override public void surfaceCreated(SurfaceHolder h) { ready = true; if (screen >= 0) Native.setSurface(screen, h.getSurface(), hz()); }
    @Override public void surfaceChanged(SurfaceHolder h, int format, int w, int ht) {}
    @Override public void surfaceDestroyed(SurfaceHolder h) { ready = false; if (screen >= 0) Native.setSurface(screen, null, 60); }

    @Override public boolean onTouchEvent(MotionEvent e) {
        if (screen != 1) return false;
        int a = e.getActionMasked();
        boolean down = a != MotionEvent.ACTION_UP && a != MotionEvent.ACTION_CANCEL;
        if (a == MotionEvent.ACTION_DOWN) requestUnbufferedDispatch(e);      // each movement at once, not with the next refresh
        if (buzz && a == MotionEvent.ACTION_DOWN) performHapticFeedback(HapticFeedbackConstants.VIRTUAL_KEY);
        Native.touch(down, (int) (e.getX() * 256 / Math.max(1, getWidth())), (int) (e.getY() * 192 / Math.max(1, getHeight())));
        return true;
    }
}
