package dev.twinnative;

import android.content.Context;
import android.view.MotionEvent;
import android.view.SurfaceHolder;
import android.view.SurfaceView;

/** One DS screen: as large as fits at 4:3. The bottom one is touched. */
final class ScreenView extends SurfaceView implements SurfaceHolder.Callback {
    private int screen;
    private boolean ready;

    ScreenView(Context c, int screen) {
        super(c);
        this.screen = screen;
        getHolder().addCallback(this);
    }

    /** Shows the other screen here. Clear both views' screens first (show(-1)), then set them. */
    void show(int s) {
        if (ready && screen >= 0) Native.setSurface(screen, null);
        screen = s;
        if (ready && screen >= 0) Native.setSurface(screen, getHolder().getSurface());
    }

    @Override protected void onMeasure(int w, int h) {
        int mw = MeasureSpec.getSize(w), mh = MeasureSpec.getSize(h), sw = Math.min(mw, mh * 4 / 3);
        setMeasuredDimension(sw, sw * 3 / 4);
    }

    @Override public void surfaceCreated(SurfaceHolder h) { ready = true; if (screen >= 0) Native.setSurface(screen, h.getSurface()); }
    @Override public void surfaceChanged(SurfaceHolder h, int format, int w, int ht) {}
    @Override public void surfaceDestroyed(SurfaceHolder h) { ready = false; if (screen >= 0) Native.setSurface(screen, null); }

    @Override public boolean onTouchEvent(MotionEvent e) {
        if (screen != 1) return false;
        int a = e.getActionMasked();
        boolean down = a != MotionEvent.ACTION_UP && a != MotionEvent.ACTION_CANCEL;
        Native.touch(down, (int) (e.getX() * 256 / Math.max(1, getWidth())), (int) (e.getY() * 192 / Math.max(1, getHeight())));
        return true;
    }
}
