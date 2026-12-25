package dev.twinnative;

import android.app.Activity;
import android.app.AlertDialog;
import android.app.Presentation;
import android.content.ContentValues;
import android.content.pm.PackageManager;
import android.graphics.Bitmap;
import android.graphics.BitmapFactory;
import android.graphics.Color;
import android.hardware.display.DisplayManager;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.os.Environment;
import android.os.Handler;
import android.os.Looper;
import android.os.Process;
import android.os.SystemClock;
import android.provider.MediaStore;
import android.view.Display;
import android.view.Gravity;
import android.view.InputDevice;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.View;
import android.view.ViewGroup;
import android.view.WindowInsets;
import android.view.WindowInsetsController;
import android.view.WindowManager;
import android.widget.FrameLayout;
import android.widget.ImageView;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;
import android.widget.Toast;
import java.io.File;
import java.io.FileWriter;
import java.io.IOException;
import java.io.OutputStream;
import java.io.PrintWriter;
import java.nio.file.Files;
import java.nio.file.StandardCopyOption;
import java.util.ArrayList;
import java.util.HashMap;
import java.util.List;
import java.util.Map;

/** A game: the top screen here and the bottom one on the device's second display, or both here when there is one display. */
public final class GameActivity extends Activity implements DisplayManager.DisplayListener {
    private static final int A = 1, B = 2, SELECT = 4, START = 8, RIGHT = 16, LEFT = 32, UP = 64, DOWN = 128, R = 256, L = 512, X = 1024, Y = 2048, BLOW = 1 << 12, LID = 1 << 13;
    private static final Map<String, Integer> BUTTONS = Map.ofEntries(Map.entry("a", A), Map.entry("b", B), Map.entry("select", SELECT), Map.entry("start", START), Map.entry("right", RIGHT), Map.entry("left", LEFT),
        Map.entry("up", UP), Map.entry("down", DOWN), Map.entry("r", R), Map.entry("l", L), Map.entry("x", X), Map.entry("y", Y), Map.entry("blow", BLOW));

    private final Handler ui = new Handler(Looper.getMainLooper());
    private Game game;
    private String title;
    private Look look;
    private Settings all, set;
    private DisplayManager displays;
    private FrameLayout root, over;             // over: the pages of the menu, when it is open
    private LinearLayout screens;
    private TextView status;
    private ScreenView first, second;
    private Presentation other;
    private AlertDialog failed;
    private boolean started, front, swapped, upper, fast, lid;   // upper: the setting `swapped` last came from
    private int pressed, stick, held, shownOn = -1;
    private long since;                         // when this stretch of playing began; 0 while paused
    private final Map<Integer, String> keys = new HashMap<>();
    private String layout = "";                 // the settings the screens were laid out for

    @Override protected void onCreate(Bundle b) {
        super.onCreate(b);
        String dir = getIntent().getStringExtra("dir");
        if (dir == null) { finish(); return; }
        title = String.valueOf(getIntent().getStringExtra("title"));
        game = new Game(new File(dir));
        watchErrors();
        all = Settings.app(this);
        set = new Settings(game.settings(), all);
        look = new Look(this, all.get("theme"));
        swapped = upper = set.on("swapped");
        displays = getSystemService(DisplayManager.class);
        getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        root = new FrameLayout(this);
        root.setBackgroundColor(Color.BLACK);
        screens = new LinearLayout(this);
        screens.setGravity(Gravity.CENTER);
        root.addView(screens, new FrameLayout.LayoutParams(-1, -1));
        status = new TextView(this);
        status.setTextColor(Color.WHITE);
        status.setTextSize(15);
        status.setShadowLayer(4, 0, 0, Color.BLACK);
        status.setPadding(look.dp(12), look.dp(12), look.dp(12), look.dp(12));
        root.addView(status, new FrameLayout.LayoutParams(-2, -2, Gravity.TOP | Gravity.START));
        over = new FrameLayout(this);
        over.setVisibility(View.GONE);
        root.addView(over, new FrameLayout.LayoutParams(-1, -1));
        setContentView(root);
        getWindow().getDecorView().requestUnbufferedDispatch(InputDevice.SOURCE_CLASS_JOYSTICK);       // the stick and some D-pads: at once, as for touches
        root.post(this::hideBars);
        status.setText("Compiling " + title + "…");
        readKeys();
        new Thread(this::load).start();
    }

    private void load() {
        try { game.keepSave(); } catch (IOException e) { android.util.Log.w("TwinNative", "the save was not copied", e); }
        try { if (game.log().isFile()) Files.move(game.log().toPath(), game.lastLog().toPath(), StandardCopyOption.REPLACE_EXISTING); } catch (IOException ignored) { }
        String m = game.build(this, false);
        if (!m.startsWith("!")) {
            String e = start();
            if (e != null) {            // from another version of the app, or damaged: compile it again, once
                m = game.build(this, true);
                e = m.startsWith("!") ? m.substring(1) : start();
            }
            m = e == null ? "" : "!" + e;
        }
        String r = m;
        ui.post(() -> { if (isDestroyed()) return; if (r.startsWith("!")) fail(r.substring(1)); else ready(); });
    }

    private String start() {
        Native.owner(set.get("name"), set.get("message"), set.number("colour"), set.number("language"), set.number("month"), set.number("day"));
        applyPlay();
        String e = Native.start(game.rom().getPath(), game.pack().getPath(), game.save().getPath(), game.readSaveType(), game.missed().getPath(), game.log().getPath(), about());
        if (e == null) Native.pause(true);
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
        applyPicture();
        cheats();
        if (set.on("autoLoad") && game.state("auto").isFile()) {
            String e = Native.state(Native.FETCH, game.state("auto").getPath());
            if (e != null) say("The last state was not used: " + e + ".");
            else if (set.on("clockSync")) Native.state(Native.CLOCK, "");
        }
        layout();
        if (front && over.getChildCount() == 0) go();
        ui.postDelayed(this::tick, 1000);
    }

    private void fail(String why) {
        started = false;
        if (failed != null) return;
        failed = look.dialog().setTitle("The game cannot run").setMessage(why + "\n\nHold the game in the library to export the log.").setPositiveButton("Close", (d, w) -> finish()).setOnCancelListener(d -> finish()).show();
    }

    private void say(String s) { Toast.makeText(this, s, Toast.LENGTH_SHORT).show(); }

    private void tick() {
        if (isDestroyed() || !started) return;
        String s = Native.stats();
        if (s != null && s.startsWith("!")) { stopClock(); fail(s.substring(1)); return; }
        showStatus(s);
        ui.postDelayed(this::tick, 1000);
    }
    private void showStatus(String s) {
        int how = set.number("stats");
        status.setText((fast ? "▶▶  " : "") + (lid ? "Lid closed  " : "") + (s == null || how == 0 ? "" : how == 1 && s.contains(" fps") ? s.substring(0, s.indexOf(" fps") + 4) : s));
    }

    // ---- running and standing still ----

    private void go() { Native.pause(false); since = SystemClock.elapsedRealtime(); }
    private void stopClock() {
        if (since == 0) return;
        game.addPlayed((SystemClock.elapsedRealtime() - since) / 1000);
        since = 0;
    }
    private void halt() { releaseAll(); Native.pause(true); stopClock(); }

    private void applyPicture() {
        String f = set.get("filter");
        Native.picture(set.number("scale"), set.number("smooth"), set.on("soften"), f.equals("smooth") ? 1 : f.equals("grid") ? 2 : f.equals("lines") ? 3 : 0, set.on("colours"), set.on("adapt"), set.get("renderer").equals("gpu"), set.number("textures"));
        Native.effect(set.number("effect"), set.number("strength"), set.number("effectOn"), set.number("effect") == Settings.OWN_EFFECT ? Settings.ownEffect(this) : null);
    }
    private void applyPlay() { Native.play(set.number("fast"), set.on("fastMute"), set.on("sound") ? set.number("volume") : 0, set.number("delay"), set.number("rewind"), set.number("clock")); }

    /** After a setting changed, while the menu is open. */
    private void apply() {
        applyPicture();
        applyPlay();
        readKeys();
        if (set.on("swapped") != upper) swapped = upper = set.on("swapped");
        if (!layoutKey().equals(layout)) layout();
        look = new Look(this, all.get("theme"));
        showStatus(Native.stats());
    }

    private void cheats() {
        List<String> on = new ArrayList<>();
        for (Game.Cheat c : game.cheats()) if (c.on) on.add(c.code);
        int bad = Native.cheats(on.toArray(new String[0]));
        if (bad > 0) say(bad + (bad == 1 ? " code" : " codes") + " could not be read.");
    }

    // ---- the two screens ----

    private String layoutKey() { return swapped + set.get("size") + set.get("alignUpper") + set.get("alignLower") + set.get("single") + set.get("gap") + set.get("buzz") + set.get("direct"); }

    private ScreenView screen(android.content.Context c, int which) { return new ScreenView(c, which, set.get("size"), set.on("buzz")); }
    private int align(String key) { String v = set.get(key); return Gravity.CENTER_HORIZONTAL | (v.equals("top") ? Gravity.TOP : v.equals("bottom") ? Gravity.BOTTOM : Gravity.CENTER_VERTICAL); }

    private void layout() {
        if (!started) return;
        layout = layoutKey();
        Native.touch(false, 0, 0);
        closeOther();
        screens.removeAllViews();
        Native.direct(set.on("direct"));
        Display d = Displays.second(this, displays);
        shownOn = d == null ? -1 : d.getDisplayId();
        first = screen(this, swapped ? 1 : 0);
        second = null;
        if (d != null) {
            Presentation p = new Presentation(this, d);
            second = screen(p.getContext(), swapped ? 0 : 1);
            FrameLayout f = new FrameLayout(p.getContext());
            f.setBackgroundColor(Color.BLACK);
            f.addView(second, new FrameLayout.LayoutParams(-1, -1, align("alignLower")));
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
        if (other != null) { addScreen(first, 1, 0, align("alignUpper")); return; }
        String how = set.get("single");
        boolean stack = how.equals("stack");
        screens.setOrientation(stack ? LinearLayout.VERTICAL : LinearLayout.HORIZONTAL);
        int gap = look.dp(set.number("gap")), near = Gravity.CENTER;
        if (!how.equals("one")) near = stack ? Gravity.BOTTOM | Gravity.CENTER_HORIZONTAL : Gravity.END | Gravity.CENTER_VERTICAL;      // the screens meet in the middle
        addScreen(first, how.equals("large") ? 2.4f : 1, 0, near);
        if (how.equals("one")) return;
        second = screen(this, swapped ? 0 : 1);
        addScreen(second, 1, gap, stack ? Gravity.TOP | Gravity.CENTER_HORIZONTAL : Gravity.START | Gravity.CENTER_VERTICAL);
    }

    private void addScreen(ScreenView v, float share, int gap, int where) {
        FrameLayout f = new FrameLayout(this);
        f.addView(v, new FrameLayout.LayoutParams(-1, -1, where));
        boolean stack = screens.getOrientation() == LinearLayout.VERTICAL;
        LinearLayout.LayoutParams p = stack ? new LinearLayout.LayoutParams(-1, 0, share) : new LinearLayout.LayoutParams(0, -1, share);
        if (stack) p.topMargin = gap; else p.leftMargin = gap;
        screens.addView(f, p);
    }

    private void swapScreens() {
        swapped = !swapped;
        layout = layoutKey();
        Native.touch(false, 0, 0);
        first.show(-1); if (second != null) second.show(-1);
        first.show(swapped ? 1 : 0); if (second != null) second.show(swapped ? 0 : 1);
    }

    private void closeOther() { if (other != null) { other.dismiss(); other = null; } }

    // a TV, a cast or a screen recording also comes through here: only another second screen changes the layout
    private void displaysChanged() { Display d = Displays.second(this, displays); if (started && (d == null ? -1 : d.getDisplayId()) != shownOn) layout(); }
    @Override public void onDisplayAdded(int id) { displaysChanged(); }
    @Override public void onDisplayRemoved(int id) { displaysChanged(); }
    @Override public void onDisplayChanged(int id) { displaysChanged(); }

    // ---- the buttons ----

    private void readKeys() {
        keys.clear();
        for (Settings.Item i : Settings.SECTIONS.get("Controls")) if (i.kind == Settings.KEY && set.number(i.key) != 0) keys.put(set.number(i.key), i.key.substring(4));
        if (!set.on("swapButtons")) return;
        for (Map.Entry<Integer, String> e : keys.entrySet()) { String v = e.getValue(); e.setValue(v.equals("a") ? "b" : v.equals("b") ? "a" : v.equals("x") ? "y" : v.equals("y") ? "x" : v); }
    }

    private void send() { Native.keys(pressed | stick | (lid ? LID : 0)); }

    @Override public boolean dispatchKeyEvent(KeyEvent e) {
        int code = e.getKeyCode();
        boolean down = e.getAction() == KeyEvent.ACTION_DOWN;
        if (over.getChildCount() > 0) {         // the menu's: Android moves the ring and presses
            int plain = Look.plain(code);
            if (down) held = code;
            if (plain == KeyEvent.KEYCODE_BACK || code == KeyEvent.KEYCODE_BUTTON_MODE) { if (!down && held == code && !e.isCanceled()) back(); return true; }
            return super.dispatchKeyEvent(plain == code ? e : Look.as(plain, e));
        }
        if (code == KeyEvent.KEYCODE_BACK) { if (!down && !e.isCanceled()) openMenu(); return true; }
        String what = keys.get(code);
        if (what == null) return super.dispatchKeyEvent(e);
        Integer bit = BUTTONS.get(what);
        if (bit != null) {
            pressed = down ? pressed | bit : pressed & ~bit;
            send();
            return true;
        }
        if (!started || e.getRepeatCount() > 0) return true;
        switch (what) {
            case "fast": if (!set.on("fastToggle")) setFast(down); else if (down) setFast(!fast); break;
            case "rewind":
                if (down && set.number("rewind") == 0) say("Rewind is off. Turn it on in the settings.");
                else if (set.number("rewind") != 0) { Native.rewind(down); if (!down && set.on("clockSync")) Native.state(Native.CLOCK, ""); }
                break;
            default: if (down) shortcut(what);
        }
        return true;
    }

    private void shortcut(String what) {
        switch (what) {
            case "swap": swapScreens(); break;
            case "menu": openMenu(); break;
            case "lid": lid = !lid; send(); showStatus(Native.stats()); break;
            case "shot": screenshot(); break;
            case "quickSave": store("quick"); break;
            case "quickLoad": fetch("quick"); break;
            default: break;
        }
    }

    @Override public boolean onGenericMotionEvent(MotionEvent e) {
        if (!e.isFromSource(InputDevice.SOURCE_JOYSTICK) || e.getActionMasked() != MotionEvent.ACTION_MOVE || over.getChildCount() > 0) return super.onGenericMotionEvent(e);
        boolean on = set.on("stick");
        float x = on ? e.getAxisValue(MotionEvent.AXIS_X) : 0, y = on ? e.getAxisValue(MotionEvent.AXIS_Y) : 0, hx = e.getAxisValue(MotionEvent.AXIS_HAT_X), hy = e.getAxisValue(MotionEvent.AXIS_HAT_Y);
        stick = (x > .45f || hx > .5f ? RIGHT : 0) | (x < -.45f || hx < -.5f ? LEFT : 0) | (y > .45f || hy > .5f ? DOWN : 0) | (y < -.45f || hy < -.5f ? UP : 0);
        send();
        return true;
    }

    private void setFast(boolean on) { fast = on; Native.fastForward(on); if (started) showStatus(Native.stats()); }
    private void releaseAll() {
        pressed = stick = 0;
        if (fast && !set.on("fastToggle")) setFast(false);
        Native.rewind(false);
        send();
        Native.touch(false, 0, 0);
    }

    // ---- save states and pictures ----

    private Bitmap picture() {
        int[] px = new int[256 * 384];
        Native.shot(px);
        for (int i = 0; i < px.length; i++) px[i] |= 0xFF000000;
        return Bitmap.createBitmap(px, 256, 384, Bitmap.Config.ARGB_8888);
    }
    private boolean store(String slot) {
        File f = game.state(slot);
        if (!f.getParentFile().isDirectory() && !f.getParentFile().mkdirs()) { say("There is no storage for the state."); return false; }
        String e = Native.state(Native.STORE, f.getPath());
        if (e == null) Game.writePicture(game.stateShot(slot), picture());
        say(e == null ? "State saved." : "The state was not saved: " + e + ".");
        return e == null;
    }
    private boolean fetch(String slot) {
        String e = Native.state(Native.FETCH, game.state(slot).getPath());
        if (e == null && set.on("clockSync")) Native.state(Native.CLOCK, "");
        say(e == null ? "State loaded." : "The state was not loaded: " + e + ".");
        return e == null;
    }

    private void screenshot() {
        ContentValues v = new ContentValues();
        v.put(MediaStore.MediaColumns.DISPLAY_NAME, title.replaceAll("[^\\p{L}\\p{N} ._-]", "").trim() + " " + java.time.LocalDateTime.now().format(java.time.format.DateTimeFormatter.ofPattern("yyyy-MM-dd HH.mm.ss", java.util.Locale.ROOT)) + ".png");
        v.put(MediaStore.MediaColumns.MIME_TYPE, "image/png");
        v.put(MediaStore.MediaColumns.RELATIVE_PATH, Environment.DIRECTORY_PICTURES + "/TwinNative");
        try {
            Uri u = getContentResolver().insert(MediaStore.Images.Media.EXTERNAL_CONTENT_URI, v);
            if (u == null) throw new IOException("no storage");
            try (OutputStream out = getContentResolver().openOutputStream(u)) { picture().compress(Bitmap.CompressFormat.PNG, 100, out); }
            say("Saved in Pictures/TwinNative.");
        } catch (IOException | RuntimeException e) { say("The screenshot was not saved: " + e.getMessage()); }
    }

    // ---- the menu, over the standing game ----

    private void open(View page) {
        View at = getCurrentFocus();
        if (over.getChildCount() > 0 && at != null) over.getChildAt(over.getChildCount() - 1).setTag(at);       // to come back to
        page.setClickable(true);        // taps don't fall through
        page.setFocusable(false);       // clickable alone would let the page take the focus from what is on it
        over.addView(page, new FrameLayout.LayoutParams(-1, -1));
        for (int i = 0; i < over.getChildCount() - 1; i++) over.getChildAt(i).setVisibility(View.GONE);
        over.setVisibility(View.VISIBLE);
        Look.first(page);
    }
    private void back() {
        int n = over.getChildCount();
        if (n > 1) {
            over.removeViewAt(n - 1);
            over.getChildAt(n - 2).setVisibility(View.VISIBLE);
            Object at = over.getChildAt(n - 2).getTag();
            if (!(at instanceof View) || !Look.focus((View) at)) Look.first(over.getChildAt(n - 2));
            return;
        }
        over.removeAllViews();
        over.setVisibility(View.GONE);
        hideBars();
        if (front && started) go();
    }
    private void closeMenu() { while (over.getChildCount() > 0) back(); }

    private void openMenu() {
        if (!started) { finish(); return; }
        if (over.getChildCount() > 0) return;
        halt();
        game.readMine();
        open(menuPage());
    }

    private LinearLayout sheet() { LinearLayout l = look.column(); l.setBackgroundColor(look.dark ? 0xEB101715 : 0xF2F2F5F1); return l; }

    private View menuPage() {
        LinearLayout page = sheet(), body = look.column();
        body.setPadding(look.dp(24), look.dp(20), look.dp(24), look.dp(12));
        LinearLayout head = look.column();
        head.addView(look.oneLine(look.text(title, 22, look.text, true)));
        head.addView(look.text("Paused. Played " + Look.time(game.seconds) + ".", 14, look.quiet, false), look.below(2));
        body.addView(head);
        List<View> tiles = new ArrayList<>();
        tiles.add(tile("Resume", "", true, this::back));
        tiles.add(tile("Save state", "", false, () -> open(statesPage(true))));
        tiles.add(tile("Load state", "", false, () -> open(statesPage(false))));
        tiles.add(tile("Fast forward", fast ? "On" : "Off", false, () -> { setFast(!fast); closeMenu(); }));
        tiles.add(tile("Swap screens", "", false, () -> { swapScreens(); closeMenu(); }));
        tiles.add(tile("Screenshot", "", false, () -> { screenshot(); closeMenu(); }));
        tiles.add(tile("Settings", "", false, () -> {
            SettingsView v = new SettingsView(look, title, all, set, true, this::apply, null);
            v.setBackgroundColor(look.back);
            open(v);
        }));
        tiles.add(tile("Cheats", "", false, () -> { CheatsView v = new CheatsView(look, game, this::cheats); v.setBackgroundColor(look.back); open(v); }));
        tiles.add(tile(lid ? "Open the lid" : "Close the lid", "", false, () -> { shortcut("lid"); closeMenu(); }));
        tiles.add(tile("Reset", "", false, () -> confirm("Reset the game?", "It starts from the beginning, with what you saved in it.", "Reset", () -> {
            String e = Native.state(Native.RESET, "");
            if (e != null) say("That did not work: " + e + ".");
            closeMenu();
        })));
        tiles.add(tile("Quit", "", false, () -> { if (set.on("autoSave")) finish(); else confirm("Quit the game?", "What you did since you last saved in the game is lost.", "Quit", this::finish); }));
        boolean broad = getResources().getConfiguration().screenWidthDp >= 560;
        rows(body, tiles, broad ? 3 : 2, 8);
        ScrollView s = Look.still(new ScrollView(this));
        s.addView(body, new FrameLayout.LayoutParams(-1, -2));
        page.addView(s, new LinearLayout.LayoutParams(-1, 0, 1));
        page.addView(look.hints("A", "Choose", "B", "Back to the game"));
        return page;
    }

    private void rows(LinearLayout body, List<View> views, int columns, int gap) {
        for (int i = 0; i < views.size(); i += columns) {
            LinearLayout r = new LinearLayout(this);
            for (int k = i; k < i + columns; k++) {
                LinearLayout.LayoutParams p = k < views.size() ? Look.share() : new LinearLayout.LayoutParams(0, 1, 1);
                if (k > i) p.leftMargin = look.dp(gap);
                r.addView(k < views.size() ? views.get(k) : new View(this), p);
            }
            body.addView(r, look.below(i == 0 ? 16 : gap));
        }
    }

    private View tile(String name, String value, boolean main, Runnable run) {
        LinearLayout r = look.row();
        r.setMinimumHeight(look.dp(52));
        r.setPadding(look.dp(16), 0, look.dp(16), 0);
        r.setBackground(look.shape(main ? look.accent : look.raised, 12));
        look.ring(r, 12);
        r.addView(look.oneLine(look.text(name, 16, main ? look.onAccent : look.text, true)), Look.share());
        if (!value.isEmpty()) r.addView(look.text(value, 14, look.accent, true), look.after(8));
        r.setOnClickListener(v -> run.run());
        return r;
    }

    private void confirm(String what, String more, String yes, Runnable then) {
        look.dialog().setTitle(what).setMessage(more).setPositiveButton(yes, (d, w) -> then.run()).setNegativeButton("Cancel", null).show();
    }

    private View statesPage(boolean save) {
        LinearLayout page = sheet(), body = look.column();
        body.setPadding(look.dp(24), look.dp(20), look.dp(24), look.dp(12));
        body.addView(look.text(save ? "Save state" : "Load state", 22, look.text, true));
        List<View> cards = new ArrayList<>();
        for (int i = 1; i <= 8; i++) cards.add(slot("" + i, "Slot " + i, save));
        if (!save) { cards.add(slot("quick", "Quick state", false)); cards.add(slot("auto", "On leaving", false)); }
        rows(body, cards, getResources().getConfiguration().screenWidthDp >= 560 ? 4 : 2, 10);
        body.addView(look.text(save ? "A state is the whole console at this moment. The game's own save is safer for the long run: states may not survive an update of TwinNative." : "Loading a state also brings back the game's save from that time.", 13, look.quiet, false), look.below(12));
        ScrollView s = Look.still(new ScrollView(this));
        s.addView(body, new FrameLayout.LayoutParams(-1, -2));
        page.addView(s, new LinearLayout.LayoutParams(-1, 0, 1));
        page.addView(look.hints("A", save ? "Save here" : "Load", "B", "Back"));
        return page;
    }

    private View slot(String slot, String name, boolean save) {
        File f = game.state(slot);
        boolean used = f.isFile();
        LinearLayout c = look.column();
        c.setPadding(look.dp(8), look.dp(8), look.dp(8), look.dp(8));
        c.setBackground(look.shape(look.raised, 12));
        FrameLayout pic = new FrameLayout(this);
        pic.setBackground(look.shape(look.card, 8));
        pic.setClipToOutline(true);
        Bitmap b = used ? BitmapFactory.decodeFile(game.stateShot(slot).getPath()) : null;
        if (b != null) {
            ImageView v = new ImageView(this);
            v.setImageBitmap(b.getHeight() == 384 ? Bitmap.createBitmap(b, 0, 0, 256, 192) : b);
            v.setScaleType(ImageView.ScaleType.CENTER_CROP);
            pic.addView(v, new FrameLayout.LayoutParams(-1, -1));
        } else pic.addView(look.text(used ? "" : "Empty", 13, look.quiet, false), new FrameLayout.LayoutParams(-2, -2, Gravity.CENTER));
        c.addView(pic, new LinearLayout.LayoutParams(-1, look.dp(96)));
        c.addView(look.oneLine(look.text(name, 14, look.text, true)), look.below(6));
        c.addView(look.oneLine(look.text(used ? java.time.Instant.ofEpochMilli(f.lastModified()).atZone(java.time.ZoneId.systemDefault()).format(java.time.format.DateTimeFormatter.ofPattern("d MMM, HH:mm")) : " ", 12, look.quiet, false)));
        look.ring(c, 12);
        if (!save && !used) { c.setAlpha(.5f); c.setFocusable(false); }
        c.setOnClickListener(v -> {
            if (!save) { if (used && fetch(slot)) closeMenu(); }
            else if (used) confirm("Replace this state?", name + " already holds one.", "Replace", () -> { if (store(slot)) closeMenu(); });
            else if (store(slot)) closeMenu();
        });
        return c;
    }

    private void hideBars() {
        WindowInsetsController c = getWindow().getInsetsController();
        if (c == null) return;
        c.setSystemBarsBehavior(WindowInsetsController.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE);
        c.hide(WindowInsets.Type.systemBars());
    }

    // ---- coming and going ----

    @Override protected void onStart() { super.onStart(); if (displays != null) displays.registerDisplayListener(this, ui); if (over != null) layout(); }
    @Override protected void onResume() {
        super.onResume();
        front = true;
        hideBars();
        if (!started) return;
        if (set.on("clockSync")) Native.state(Native.CLOCK, "");
        if (over.getChildCount() == 0) go();
    }
    @Override protected void onPause() {        // the save is on disk when this returns, and the library has its picture
        front = false;
        if (started) { halt(); Game.writePicture(game.shot(), picture()); }
        super.onPause();
    }
    @Override protected void onStop() {
        if (displays != null) displays.unregisterDisplayListener(this);
        if (started && set.on("autoSave")) {
            File f = game.state("auto");
            if (f.getParentFile().isDirectory() || f.getParentFile().mkdirs())
                if (Native.state(Native.STORE, f.getPath()) == null) Game.writePicture(game.stateShot("auto"), picture());
        }
        closeOther();
        super.onStop();
    }

    @Override protected void onDestroy() {
        super.onDestroy();
        if (game == null) return;
        Native.stop();
        Process.killProcess(Process.myPid());       // the machine is one per process: the next game gets a new one
    }
}
