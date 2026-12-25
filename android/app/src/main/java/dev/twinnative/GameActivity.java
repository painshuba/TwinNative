package dev.twinnative;

import android.app.Activity;
import android.app.AlertDialog;
import android.app.Presentation;
import android.content.SharedPreferences;
import android.content.pm.PackageManager;
import android.graphics.Color;
import android.hardware.display.DisplayManager;
import android.os.Build;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.os.Process;
import android.view.Display;
import android.view.Gravity;
import android.view.InputDevice;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.View;
import android.view.WindowInsets;
import android.view.WindowInsetsController;
import android.view.WindowManager;
import android.widget.FrameLayout;
import android.widget.LinearLayout;
import android.widget.TextView;
import java.io.File;
import java.io.FileWriter;
import java.io.IOException;
import java.io.PrintWriter;
import java.nio.file.Files;
import java.nio.file.StandardCopyOption;

/** A game: the top screen here and the bottom one on the device's second display, or both here when there is one display. */
public final class GameActivity extends Activity implements DisplayManager.DisplayListener {
    private static final int A = 1, B = 2, SELECT = 4, START = 8, RIGHT = 16, LEFT = 32, UP = 64, DOWN = 128, R = 256, L = 512, X = 1024, Y = 2048;

    private final Handler ui = new Handler(Looper.getMainLooper());
    private Game game;
    private SharedPreferences prefs;
    private DisplayManager displays;
    private LinearLayout screens;
    private TextView status;
    private ScreenView first, second;
    private Presentation other;
    private AlertDialog menu;
    private boolean started, front, swapped, swapButtons, fast, showStats;
    private int pressed, stick, shownOn = -1;

    @Override protected void onCreate(Bundle b) {
        super.onCreate(b);
        String dir = getIntent().getStringExtra("dir");
        if (dir == null) { finish(); return; }
        game = new Game(new File(dir));
        watchErrors();
        prefs = getSharedPreferences("play", MODE_PRIVATE);
        swapButtons = prefs.getBoolean("swapButtons", false);
        showStats = prefs.getBoolean("stats", false);
        displays = getSystemService(DisplayManager.class);
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        FrameLayout root = new FrameLayout(this);
        root.setBackgroundColor(Color.BLACK);
        screens = new LinearLayout(this);
        screens.setGravity(Gravity.CENTER);
        root.addView(screens, new FrameLayout.LayoutParams(-1, -1));
        status = new TextView(this);
        status.setTextColor(Color.WHITE);
        status.setTextSize(16);
        status.setShadowLayer(4, 0, 0, Color.BLACK);
        int p = Math.round(12 * getResources().getDisplayMetrics().density);
        status.setPadding(p, p, p, p);
        root.addView(status, new FrameLayout.LayoutParams(-2, -2, Gravity.TOP | Gravity.START));
        setContentView(root);
        root.post(this::hideBars);
        status.setText("Compiling " + getIntent().getStringExtra("title") + "…");
        new Thread(this::load).start();
    }

    private void load() {
        try { game.keepSave(); } catch (IOException e) { android.util.Log.w("TwinNative", "the save was not copied", e); }
        try { if (game.log().isFile()) Files.move(game.log().toPath(), game.lastLog().toPath(), StandardCopyOption.REPLACE_EXISTING); } catch (IOException ignored) { }
        String m = game.build(false);
        if (!m.startsWith("!")) {
            String e = start();
            if (e != null) {            // from another version of the app, or damaged: compile it again, once
                m = game.build(true);
                e = m.startsWith("!") ? m.substring(1) : start();
            }
            m = e == null ? "" : "!" + e;
        }
        String r = m;
        ui.post(() -> { if (isDestroyed()) return; if (r.startsWith("!")) fail(r.substring(1)); else ready(); });
    }

    private String start() {
        String e = Native.start(game.rom().getPath(), game.pack().getPath(), game.save().getPath(), game.readSaveType(), game.missed().getPath(), game.log().getPath(), about());
        if (e == null) { applyPicture(); Native.pause(!front); }
        return e;
    }

    private String about() {
        String v;
        try { v = getPackageManager().getPackageInfo(getPackageName(), 0).versionName; } catch (PackageManager.NameNotFoundException e) { v = "?"; }
        return "TwinNative " + v + ", " + Build.MANUFACTURER + " " + Build.MODEL + ", Android " + Build.VERSION.RELEASE + ", game " + game.dir.getName() + ", displays" + Displays.describe(displays);
    }

    /** An error in the app's own code also ends up in the game's log. */
    private void watchErrors() {
        Thread.UncaughtExceptionHandler before = Thread.getDefaultUncaughtExceptionHandler();
        Thread.setDefaultUncaughtExceptionHandler((t, e) -> {
            try (PrintWriter w = new PrintWriter(new FileWriter(game.log(), true))) { w.println("\nCRASH in the app:"); e.printStackTrace(w); } catch (IOException ignored) { }
            if (before != null) before.uncaughtException(t, e);
        });
    }

    private void ready() {
        started = true;
        status.setText("");
        Native.pause(!front);
        layout();
        ui.postDelayed(this::tick, 1000);
    }

    private void fail(String why) {
        if (menu != null) menu.dismiss();
        menu = new AlertDialog.Builder(this).setTitle("The game cannot run").setMessage(why + "\n\nThe library's long-press menu exports the log.").setPositiveButton("Close", (d, w) -> finish()).setOnCancelListener(d -> finish()).show();
    }

    private void tick() {
        if (isDestroyed() || !started) return;
        String s = Native.stats();
        if (s != null && s.startsWith("!")) { started = false; fail(s.substring(1)); return; }
        status.setText(showStats ? s : fast ? "▶▶" : "");
        ui.postDelayed(this::tick, 1000);
    }

    // ---- the two screens ----

    private void layout() {
        if (!started) return;
        Native.touch(false, 0, 0);
        closeOther();
        screens.removeAllViews();
        Display d = Displays.second(this, displays);
        shownOn = d == null ? -1 : d.getDisplayId();
        first = new ScreenView(this, swapped ? 1 : 0);
        second = null;
        if (d != null) {
            Presentation p = new Presentation(this, d);
            second = new ScreenView(p.getContext(), swapped ? 0 : 1);
            FrameLayout f = new FrameLayout(p.getContext());
            f.setBackgroundColor(Color.BLACK);
            f.addView(second, new FrameLayout.LayoutParams(-1, -1, Gravity.CENTER));
            p.setContentView(f);
            p.setCancelable(false);
            if (p.getWindow() != null)      // touched, but the buttons stay with this window
                p.getWindow().addFlags(WindowManager.LayoutParams.FLAG_NOT_FOCUSABLE | WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON | WindowManager.LayoutParams.FLAG_FULLSCREEN);
            try {
                p.show();
                other = p;
                f.setSystemUiVisibility(View.SYSTEM_UI_FLAG_HIDE_NAVIGATION | View.SYSTEM_UI_FLAG_FULLSCREEN | View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY);
            } catch (WindowManager.InvalidDisplayException e) { p.dismiss(); second = null; }
        }
        boolean two = other != null;
        addScreen(first, two);
        if (!two) { second = new ScreenView(this, swapped ? 0 : 1); addScreen(second, false); }
    }

    private void addScreen(ScreenView v, boolean alone) {
        FrameLayout f = new FrameLayout(this);
        f.addView(v, new FrameLayout.LayoutParams(-1, -1, Gravity.CENTER));
        screens.addView(f, alone ? new LinearLayout.LayoutParams(-1, -1) : new LinearLayout.LayoutParams(0, -1, 1));
    }

    private void swapScreens() {
        swapped = !swapped;
        Native.touch(false, 0, 0);
        first.show(-1); second.show(-1);
        first.show(swapped ? 1 : 0); second.show(swapped ? 0 : 1);
    }

    private void closeOther() { if (other != null) { other.dismiss(); other = null; } }

    // a TV, a cast or a screen recording also comes through here: only another second screen changes the layout
    private void displaysChanged() { Display d = Displays.second(this, displays); if (started && (d == null ? -1 : d.getDisplayId()) != shownOn) layout(); }
    @Override public void onDisplayAdded(int id) { displaysChanged(); }
    @Override public void onDisplayRemoved(int id) { displaysChanged(); }
    @Override public void onDisplayChanged(int id) { displaysChanged(); }

    // ---- the buttons ----

    private int button(int code) {
        switch (code) {
            case KeyEvent.KEYCODE_BUTTON_A: return swapButtons ? B : A;
            case KeyEvent.KEYCODE_BUTTON_B: return swapButtons ? A : B;
            case KeyEvent.KEYCODE_BUTTON_X: return swapButtons ? Y : X;
            case KeyEvent.KEYCODE_BUTTON_Y: return swapButtons ? X : Y;
            case KeyEvent.KEYCODE_BUTTON_L1: return L;
            case KeyEvent.KEYCODE_BUTTON_R1: return R;
            case KeyEvent.KEYCODE_BUTTON_START: return START;
            case KeyEvent.KEYCODE_BUTTON_SELECT: return SELECT;
            case KeyEvent.KEYCODE_DPAD_UP: return UP;
            case KeyEvent.KEYCODE_DPAD_DOWN: return DOWN;
            case KeyEvent.KEYCODE_DPAD_LEFT: return LEFT;
            case KeyEvent.KEYCODE_DPAD_RIGHT: return RIGHT;
            default: return 0;
        }
    }

    @Override public boolean dispatchKeyEvent(KeyEvent e) {
        int code = e.getKeyCode(), bit = button(code);
        boolean down = e.getAction() == KeyEvent.ACTION_DOWN;
        if (bit != 0) {
            pressed = down ? pressed | bit : pressed & ~bit;
            Native.keys(pressed | stick);
            return true;
        }
        if (code == KeyEvent.KEYCODE_BUTTON_R2) { if (e.getRepeatCount() == 0) setFast(down); return true; }
        if (code == KeyEvent.KEYCODE_BACK || code == KeyEvent.KEYCODE_BUTTON_MODE) { if (!down && !e.isCanceled()) openMenu(); return true; }
        return super.dispatchKeyEvent(e);
    }

    @Override public boolean onGenericMotionEvent(MotionEvent e) {
        if (!e.isFromSource(InputDevice.SOURCE_JOYSTICK) || e.getActionMasked() != MotionEvent.ACTION_MOVE) return super.onGenericMotionEvent(e);
        float x = e.getAxisValue(MotionEvent.AXIS_X), y = e.getAxisValue(MotionEvent.AXIS_Y), hx = e.getAxisValue(MotionEvent.AXIS_HAT_X), hy = e.getAxisValue(MotionEvent.AXIS_HAT_Y);
        stick = (x > .45f || hx > .5f ? RIGHT : 0) | (x < -.45f || hx < -.5f ? LEFT : 0) | (y > .45f || hy > .5f ? DOWN : 0) | (y < -.45f || hy < -.5f ? UP : 0);
        Native.keys(pressed | stick);
        return true;
    }

    private void setFast(boolean on) { fast = on; Native.fastForward(on); if (started && !showStats) status.setText(on ? "▶▶" : ""); }

    private void openMenu() {
        if (!started) { finish(); return; }
        if (menu != null && menu.isShowing()) return;
        releaseAll();
        String[] what = {"Resume", fast ? "Normal speed" : "Fast forward (or hold R2)", "Picture: resolution and frame rate", "Swap screens", swapButtons ? "A/B and X/Y: swapped" : "A/B and X/Y: as labelled", showStats ? "Hide speed" : "Show speed", "Quit"};
        show(new AlertDialog.Builder(this).setItems(what, (d, i) -> {
            switch (i) {
                case 1: setFast(!fast); break;
                case 2: pictureMenu(); break;
                case 3: swapScreens(); break;
                case 4: swapButtons = !swapButtons; prefs.edit().putBoolean("swapButtons", swapButtons).apply(); break;
                case 5: showStats = !showStats; prefs.edit().putBoolean("stats", showStats).apply(); break;
                case 6: finish(); break;
                default: break;
            }
        }));
    }

    /** Shows a menu over the paused game; the game goes on when the last one closes. */
    private void show(AlertDialog.Builder b) {
        Native.pause(true);
        AlertDialog[] me = new AlertDialog[1];
        b.setOnDismissListener(d -> { if (menu != me[0]) return; menu = null; hideBars(); if (front && !isFinishing()) Native.pause(false); });
        me[0] = b.create();
        menu = me[0];
        me[0].show();
    }

    private static final String[] SCALES = {"1x: as on the DS", "2x", "3x", "4x", "5x", "6x"};
    private static final int[] RATES = {0, 60, 120};
    private static final String[] RATE_NAMES = {"The game's own", "Smooth, up to 60 fps", "Smooth, up to 120 fps"};
    private int scale() { return Math.max(1, Math.min(6, prefs.getInt("scale", 1))); }
    private int rate() { int r = prefs.getInt("smooth", 0); return r == 120 ? 2 : r == 60 ? 1 : 0; }
    private boolean soften() { return prefs.getBoolean("soften", false); }
    private void applyPicture() { Native.picture(scale(), RATES[rate()], soften()); }

    private void pictureMenu() {
        String[] what = {"3D resolution: " + SCALES[scale() - 1], "Frame rate: " + RATE_NAMES[rate()], "2D graphics: " + (soften() ? "softened" : "sharp pixels"), "Done"};
        show(new AlertDialog.Builder(this).setTitle("Picture").setItems(what, (d, i) -> {
            if (i == 0) choose("3D resolution", SCALES, scale() - 1, n -> prefs.edit().putInt("scale", n + 1).apply());
            else if (i == 1) choose("Frame rate", RATE_NAMES, rate(), n -> prefs.edit().putInt("smooth", RATES[n]).apply());
            else if (i == 2) { prefs.edit().putBoolean("soften", !soften()).apply(); applyPicture(); pictureMenu(); }
        }));
    }

    private void choose(String title, String[] names, int now, java.util.function.IntConsumer store) {
        show(new AlertDialog.Builder(this).setTitle(title).setSingleChoiceItems(names, now, (d, n) -> { store.accept(n); applyPicture(); pictureMenu(); d.dismiss(); }));
    }

    private void releaseAll() { pressed = stick = 0; Native.keys(0); Native.touch(false, 0, 0); }

    private void hideBars() {
        WindowInsetsController c = getWindow().getInsetsController();
        if (c == null) return;
        c.setSystemBarsBehavior(WindowInsetsController.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE);
        c.hide(WindowInsets.Type.systemBars());
    }

    // ---- coming and going ----

    @Override protected void onStart() { super.onStart(); if (displays != null) displays.registerDisplayListener(this, ui); layout(); }
    @Override protected void onResume() { super.onResume(); front = true; hideBars(); if (started && menu == null) Native.pause(false); }
    @Override protected void onPause() { front = false; if (started) { releaseAll(); Native.pause(true); } super.onPause(); }     // the save is on disk when this returns
    @Override protected void onStop() { if (displays != null) displays.unregisterDisplayListener(this); closeOther(); super.onStop(); }

    @Override protected void onDestroy() {
        super.onDestroy();
        Native.stop();
        Process.killProcess(Process.myPid());       // the machine is one per process: the next game gets a new one
    }
}
