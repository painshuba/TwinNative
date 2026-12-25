package dev.twinnative;

import android.app.Activity;
import android.app.ActivityManager;
import android.app.AlertDialog;
import android.app.ApplicationExitInfo;
import android.content.Intent;
import android.content.SharedPreferences;
import android.database.Cursor;
import android.graphics.Bitmap;
import android.graphics.BitmapFactory;
import android.graphics.drawable.BitmapDrawable;
import android.graphics.drawable.GradientDrawable;
import android.net.Uri;
import android.os.Bundle;
import android.provider.DocumentsContract;
import android.provider.OpenableColumns;
import android.text.InputType;
import android.view.Gravity;
import android.view.KeyEvent;
import android.view.View;
import android.view.ViewGroup;
import android.view.Window;
import android.view.WindowInsetsController;
import android.widget.EditText;
import android.widget.FrameLayout;
import android.widget.HorizontalScrollView;
import android.widget.ImageView;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;
import android.widget.Toast;
import java.io.File;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.util.ArrayDeque;
import java.util.ArrayList;
import java.util.HashMap;
import java.util.List;
import java.util.Locale;
import java.util.Map;

/** The games: what was played last, all of them as cards or a list, and what can be done with one. */
public final class LibraryActivity extends Activity {
    private static final int ADD = 1, IMPORT_SAVE = 2, EXPORT_SAVE = 3, EXPORT_LOG = 4, SETTINGS = 5, COVER = 6;
    private static final String[] TYPES = {"", "eeprom512", "eeprom8k", "eeprom64k", "eeprom128k", "flash256k", "flash512k", "flash1m", "flash8m", "fram32k"};
    private static final String[] TYPE_NAMES = {"Automatic", "EEPROM 512 bytes", "EEPROM 8 KB", "EEPROM 64 KB", "EEPROM 128 KB", "Flash 256 KB", "Flash 512 KB", "Flash 1 MB", "Flash 8 MB", "FRAM 32 KB"};
    private static final String[] SORTS = {"A–Z", "Recent", "Most played"};

    private List<Game> games = new ArrayList<>();
    private Game picked;        // the game a file picker was opened for
    private Look look;
    private Settings settings;
    private SharedPreferences ui;
    private String search = "", focused;        // focused: the folder of the game the buttons are on
    private boolean favourites, busy, due, front;
    private ScrollView scroll;
    private final Map<View, Game> cards = new HashMap<>();

    @Override protected void onCreate(Bundle b) {
        super.onCreate(b);
        if (b != null && b.getString("picked") != null) picked = new Game(new File(b.getString("picked")));
        settings = Settings.app(this);
        ui = getSharedPreferences("library", MODE_PRIVATE);
        if (b == null) openGiven(getIntent());
    }

    @Override protected void onNewIntent(Intent i) { super.onNewIntent(i); openGiven(i); }
    @Override protected void onResume() { super.onResume(); front = true; settings.load(); reload(); afterCrash(); }
    @Override protected void onPause() { front = false; super.onPause(); }
    @Override protected void onSaveInstanceState(Bundle b) { super.onSaveInstanceState(b); if (picked != null) b.putString("picked", picked.dir.getPath()); }
    @Override public void onConfigurationChanged(android.content.res.Configuration c) { super.onConfigurationChanged(c); build(); }

    private void say(String s) { Toast.makeText(this, s, Toast.LENGTH_LONG).show(); }
    private void reload() { games = Place.reachable(this) ? Game.all(this) : new ArrayList<>(); build(); boxArt(); }

    /** Asks for the box art that is missing; the page follows at most once a second. */
    private void boxArt() {
        if (!boxes() || games.isEmpty()) return;
        String v;
        try { v = getPackageManager().getPackageInfo(getPackageName(), 0).versionName; } catch (android.content.pm.PackageManager.NameNotFoundException e) { v = "?"; }
        android.os.Handler h = new android.os.Handler(android.os.Looper.getMainLooper());
        Covers.fetch(games, v, () -> {
            if (due || isDestroyed()) return;
            due = true;
            h.postDelayed(() -> { due = false; if (!isDestroyed() && front) refresh(); }, 1000);
        });
    }
    /** Builds the page again where it was: same place, same game under the ring. */
    private void refresh() {
        Game at = cards.get(getCurrentFocus());
        if (at != null) remember(at);
        int y = scroll == null ? 0 : scroll.getScrollY();
        build();
        scroll.post(() -> scroll.scrollTo(0, y));
    }

    /** The status and navigation bars in the page's colour. */
    static void bars(Window w, Look look) {
        w.setStatusBarColor(look.back);
        w.setNavigationBarColor(look.back);
        WindowInsetsController c = w.getInsetsController();
        int light = WindowInsetsController.APPEARANCE_LIGHT_STATUS_BARS | WindowInsetsController.APPEARANCE_LIGHT_NAVIGATION_BARS;
        if (c != null) c.setSystemBarsAppearance(look.dark ? 0 : light, light);
    }

    // ---- the page ----

    private void build() {
        look = new Look(this, settings.get("theme"));
        cards.clear();
        LinearLayout page = look.column();
        page.setBackgroundColor(look.back);
        page.setFitsSystemWindows(true);
        getWindow().getDecorView().setBackgroundColor(look.back);
        bars(getWindow(), look);

        LinearLayout body = look.column();
        body.setPadding(look.dp(20), look.dp(12), look.dp(20), look.dp(16));
        body.addView(header());
        View focus = null;
        if (!Place.reachable(this)) body.addView(away(), look.below(28));
        else if (games.isEmpty()) body.addView(nothing(), look.below(28));
        else {
            Game last = null;
            for (Game g : games) if (g.last > 0 && (last == null || g.last > last.last)) last = g;
            if (last != null && search.isEmpty() && !favourites) { View c = continueCard(last); body.addView(c, look.below(14)); focus = c; }
            body.addView(filters(), look.below(16));
            List<Game> now = chosen();
            if (now.isEmpty()) body.addView(look.text(favourites && search.isEmpty() ? "No favourites yet. Hold a game to make it one." : "No game has “" + search + "” in its name.", 15, look.quiet, false), look.below(20));
            else if (ui.getBoolean("list", false)) for (Game g : now) body.addView(listRow(g), look.below(8));
            else grid(body, now);
        }
        scroll = Look.still(new ScrollView(this));
        scroll.setFillViewport(true);
        scroll.addView(body, new FrameLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT));
        page.addView(scroll, new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, 0, 1));
        if (!games.isEmpty()) page.addView(look.hints("A", "Play", "X", "Options", "Y", "Favourite", "Start", "Settings"));
        setContentView(page);
        for (Map.Entry<View, Game> e : cards.entrySet()) if (e.getValue().dir.getName().equals(focused)) focus = e.getKey();
        if (!Look.focus(focus)) Look.first(page);
    }

    private View header() {
        LinearLayout r = look.row();
        LinearLayout mark = look.column();         // the two screens
        mark.addView(block(look.accent), new LinearLayout.LayoutParams(look.dp(26), look.dp(12)));
        LinearLayout.LayoutParams p = new LinearLayout.LayoutParams(look.dp(26), look.dp(12));
        p.topMargin = look.dp(4);
        mark.addView(block(0xFFF2B84B), p);
        r.addView(mark);
        r.addView(look.text("Twin", 24, look.text, true), look.after(12));
        r.addView(look.text("Native", 24, look.accent, true), look.after(0));
        LinearLayout pills = look.row();
        if (!games.isEmpty()) {
            pills.addView(look.pill("Search", !search.isEmpty(), this::search));
            boolean list = ui.getBoolean("list", false);
            pills.addView(look.pill(list ? "Cards" : "List", false, () -> { ui.edit().putBoolean("list", !list).apply(); build(); }), look.after(8));
            pills.addView(look.pill("Add", false, this::add), look.after(8));
        }
        pills.addView(look.pill("Settings", false, this::settings), look.after(games.isEmpty() ? 0 : 8));
        if (getResources().getConfiguration().screenWidthDp >= 560) {
            r.addView(new View(this), new LinearLayout.LayoutParams(0, 1, 1));
            r.addView(pills);
            return r;
        }
        LinearLayout two = look.column();
        two.addView(r);
        two.addView(pills, look.below(12));
        return two;
    }
    private View block(int colour) { View v = new View(this); v.setBackground(look.shape(colour, 3)); return v; }

    private View away() {
        LinearLayout l = look.column();
        l.addView(look.text("The games' folder can't be reached", 22, look.text, true));
        l.addView(look.text(Place.now(this) + (android.os.Environment.isExternalStorageManager() ? " isn't there. If it is on an SD card, put the card in." : " needs Android's “All files access”, which is off."), 15, look.quiet, false), look.below(8));
        LinearLayout r = look.row();
        r.addView(look.pill("Look again", true, this::reload));
        if (!android.os.Environment.isExternalStorageManager()) r.addView(look.pill("Allow access", false, () -> SettingsActivity.access(this)), look.after(8));
        l.addView(r, look.below(16));
        return l;
    }

    private View nothing() {
        LinearLayout l = look.column();
        l.addView(look.text("Add your first game", 22, look.text, true));
        l.addView(look.text("Pick .nds files, or .zip files with one, that you dumped from your own cartridges. TwinNative compiles each one for this device the first time you start it.", 15, look.quiet, false), look.below(8));
        LinearLayout r = look.row();
        View first = look.pill("Add games", true, this::add);
        r.addView(first);
        r.addView(look.pill("Add a folder", false, () -> { try { startActivityForResult(new Intent(Intent.ACTION_OPEN_DOCUMENT_TREE), SETTINGS); } catch (android.content.ActivityNotFoundException e) { say("This device has no file picker."); } }), look.after(8));
        l.addView(r, look.below(16));
        return l;
    }

    private View filters() {
        LinearLayout r = look.row();
        r.addView(look.pill("All", !favourites, () -> { favourites = false; search = ""; build(); }));
        r.addView(look.pill("Favourites", favourites, () -> { favourites = true; build(); }), look.after(8));
        if (!search.isEmpty()) r.addView(look.pill("“" + search + "”  ×", true, () -> { search = ""; build(); }), look.after(8));
        View split = new View(this);
        split.setBackgroundColor(look.line);
        LinearLayout.LayoutParams p = new LinearLayout.LayoutParams(look.dp(1), look.dp(20));
        p.leftMargin = p.rightMargin = look.dp(12);
        r.addView(split, p);
        int sort = ui.getInt("sort", 0);
        for (int i = 0; i < SORTS.length; i++) { int k = i; r.addView(look.pill(SORTS[i], i == sort, () -> { ui.edit().putInt("sort", k).apply(); build(); }), look.after(i == 0 ? 0 : 8)); }
        HorizontalScrollView h = Look.still(new HorizontalScrollView(this));
        h.setHorizontalScrollBarEnabled(false);
        h.addView(r);
        return h;
    }

    private List<Game> chosen() {
        List<Game> out = new ArrayList<>();
        String s = search.toLowerCase(Locale.ROOT);
        for (Game g : games) if ((!favourites || g.favourite) && (s.isEmpty() || (g.shown() + " " + g.title).toLowerCase(Locale.ROOT).contains(s))) out.add(g);
        int sort = ui.getInt("sort", 0);
        if (sort == 1) out.sort((a, b) -> Long.compare(b.last, a.last));
        if (sort == 2) out.sort((a, b) -> Long.compare(b.seconds, a.seconds));
        return out;
    }

    private boolean boxes() { return settings.get("cover").equals("box"); }
    private File cover(Game g) { return Covers.of(g, settings.get("cover")); }
    /** Height for width: a DS box is nearly square, a screen is 4:3. */
    private float tall() { return boxes() ? 680f / 768 : .75f; }

    private ImageView icon(Game g) {
        ImageView v = new ImageView(this);
        if (g.icon != null) {
            BitmapDrawable d = new BitmapDrawable(getResources(), g.icon);
            d.setFilterBitmap(false);
            v.setImageDrawable(d);
        }
        v.setScaleType(ImageView.ScaleType.FIT_CENTER);
        return v;
    }

    /** The picture of a card: the cover, or the icon on a colour of its own. */
    private FrameLayout picture(Game g, float radius, int iconSize) {
        FrameLayout f = new FrameLayout(this);
        f.setBackground(look.shape(tint(g), radius));
        f.setClipToOutline(true);
        File c = cover(g);
        if (c != null) {
            ImageView v = new ImageView(this);
            Covers.show(c, v);
            v.setScaleType(ImageView.ScaleType.CENTER_CROP);
            f.addView(v, new FrameLayout.LayoutParams(-1, -1));
        } else f.addView(icon(g), new FrameLayout.LayoutParams(look.dp(iconSize), look.dp(iconSize), Gravity.CENTER));
        return f;
    }
    /** A muted colour from the icon's strongest one. */
    private int tint(Game g) {
        if (g.icon == null) return look.raised;
        float[] hsv = new float[3];
        float x = 0, y = 0;
        for (int i = 0; i < 1024; i += 3) {
            int p = g.icon.getPixel(i % 32, i / 32);
            if (p >>> 24 == 0) continue;
            android.graphics.Color.colorToHSV(p, hsv);
            x += Math.cos(Math.toRadians(hsv[0])) * hsv[1] * hsv[2]; y += Math.sin(Math.toRadians(hsv[0])) * hsv[1] * hsv[2];
        }
        float hue = (float) (Math.toDegrees(Math.atan2(y, x)) + 360) % 360;
        return android.graphics.Color.HSVToColor(new float[]{hue, look.dark ? .45f : .28f, look.dark ? .34f : .88f});
    }

    private void onGame(View v, Game g, boolean remember) {
        v.setOnClickListener(x -> play(g));
        v.setOnLongClickListener(x -> { options(g); return true; });
        v.setContentDescription(g.shown());
        if (remember) cards.put(v, g);
    }

    private View continueCard(Game g) {
        LinearLayout r = look.row();
        r.setPadding(look.dp(10), look.dp(10), look.dp(16), look.dp(10));
        r.setBackground(look.shape(look.card, 16));
        look.ring(r, 16);
        r.addView(picture(g, 10, 48), new LinearLayout.LayoutParams(look.dp(boxes() ? 108 : 128), look.dp(96)));
        LinearLayout t = look.column();
        t.setPadding(look.dp(16), 0, look.dp(12), 0);
        t.addView(look.text("Continue", 13, look.accent, true));
        t.addView(look.oneLine(look.text(g.shown(), 20, look.text, true)), look.below(2));
        t.addView(look.oneLine(look.text("Played " + Look.time(g.seconds) + ", last " + Look.ago(g.last), 14, look.quiet, false)), look.below(2));
        r.addView(t, Look.share());
        onGame(r, g, false);
        r.setTag(g);
        return r;
    }

    private void grid(LinearLayout body, List<Game> now) {
        int width = getResources().getConfiguration().screenWidthDp - 40, columns = Math.max(2, (width + 12) / 172);
        for (int i = 0; i < now.size(); i += columns) {
            LinearLayout r = new LinearLayout(this);
            for (int k = i; k < i + columns; k++) {
                LinearLayout.LayoutParams p = new LinearLayout.LayoutParams(0, look.dp((width - 12f * (columns - 1)) / columns * tall()), 1);
                if (k > i) p.leftMargin = look.dp(12);
                r.addView(k < now.size() ? card(now.get(k)) : new View(this), p);
            }
            body.addView(r, look.below(12));
        }
    }

    private View card(Game g) {
        FrameLayout f = picture(g, 12, 64);
        LinearLayout foot = look.row();
        foot.setPadding(look.dp(10), look.dp(22), look.dp(10), look.dp(9));
        foot.setBackground(new GradientDrawable(GradientDrawable.Orientation.TOP_BOTTOM, new int[]{0x00000000, 0xD9000000}));
        boolean seen = cover(g) != null;
        if (seen) foot.addView(icon(g), new LinearLayout.LayoutParams(look.dp(28), look.dp(28)));
        TextView t = look.text(g.shown(), 14, 0xFFFFFFFF, true);
        t.setMaxLines(2);
        t.setEllipsize(android.text.TextUtils.TruncateAt.END);
        LinearLayout.LayoutParams p = Look.share();
        p.leftMargin = seen ? look.dp(8) : 0;
        foot.addView(t, p);
        f.addView(foot, new FrameLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT, Gravity.BOTTOM));
        if (g.favourite) f.addView(star(), new FrameLayout.LayoutParams(-2, -2, Gravity.TOP | Gravity.END));
        look.ring(f, 12);
        onGame(f, g, true);
        return f;
    }
    private View star() { TextView s = look.text("★", 16, 0xFFF2B84B, true); s.setPadding(look.dp(8), look.dp(4), look.dp(9), look.dp(8)); s.setShadowLayer(look.dp(3), 0, 0, 0xFF000000); return s; }

    private View listRow(Game g) {
        LinearLayout r = look.row();
        r.setPadding(look.dp(12), look.dp(8), look.dp(16), look.dp(8));
        r.setBackground(look.shape(look.card, 12));
        look.ring(r, 12);
        r.addView(icon(g), new LinearLayout.LayoutParams(look.dp(40), look.dp(40)));
        LinearLayout t = look.column();
        t.setPadding(look.dp(14), 0, look.dp(12), 0);
        t.addView(look.oneLine(look.text(g.shown(), 16, look.text, true)));
        t.addView(look.oneLine(look.text(g.last > 0 ? "Played " + Look.time(g.seconds) + ", last " + Look.ago(g.last) : g.pack().isFile() ? "Not played yet" : "Compiles on its first start", 13, look.quiet, false)));
        r.addView(t, Look.share());
        if (g.favourite) r.addView(look.text("★", 16, 0xFFF2B84B, true));
        onGame(r, g, true);
        return r;
    }

    // ---- the buttons ----

    @Override public boolean dispatchKeyEvent(KeyEvent e) {
        int code = e.getKeyCode();
        if (code == KeyEvent.KEYCODE_BUTTON_X || code == KeyEvent.KEYCODE_BUTTON_Y || code == KeyEvent.KEYCODE_BUTTON_START || code == KeyEvent.KEYCODE_MENU) {
            if (e.getAction() == KeyEvent.ACTION_DOWN || e.isCanceled()) return true;
            if (code == KeyEvent.KEYCODE_BUTTON_START) { settings(); return true; }
            View at = getCurrentFocus();
            Game g = cards.get(at);
            if (g == null && at != null && at.getTag() instanceof Game) g = (Game) at.getTag();
            if (g == null) return true;
            if (code == KeyEvent.KEYCODE_BUTTON_Y) favourite(g); else options(g);
            return true;
        }
        return super.dispatchKeyEvent(code == KeyEvent.KEYCODE_BUTTON_A ? Look.as(KeyEvent.KEYCODE_DPAD_CENTER, e) : e);
    }

    private void remember(Game g) { focused = g.dir.getName(); }

    private void play(Game g) { remember(g); startActivity(new Intent(this, GameActivity.class).putExtra("dir", g.dir.getPath()).putExtra("title", g.shown())); }
    private void settings() { startActivityForResult(new Intent(this, SettingsActivity.class), SETTINGS); }
    private void settings(Game g, boolean cheats) { remember(g); startActivity(new Intent(this, SettingsActivity.class).putExtra("dir", g.dir.getPath()).putExtra("title", g.shown()).putExtra("cheats", cheats)); }
    private void add() { pick(ADD, Intent.ACTION_OPEN_DOCUMENT, null); }
    private void favourite(Game g) { remember(g); g.favourite = !g.favourite; g.writeMine(); build(); }

    private interface Take { void text(String s); }
    private void ask(String title, String now, String ok, Take take) {
        EditText e = new EditText(this);
        e.setSingleLine(true);
        e.setInputType(InputType.TYPE_CLASS_TEXT);
        e.setText(now);
        look.dialog().setTitle(title).setView(look.field(e)).setPositiveButton(ok, (d, w) -> take.text(e.getText().toString().trim())).setNegativeButton("Cancel", null).show();
    }
    private void search() { ask("Search", search, "Search", s -> { search = s; build(); }); }

    private void options(Game g) {
        picked = g;
        remember(g);
        List<String> names = new ArrayList<>();
        List<Runnable> acts = new ArrayList<>();
        java.util.function.BiConsumer<String, Runnable> o = (n, r) -> { names.add(n); acts.add(r); };
        o.accept("Play", () -> play(g));
        o.accept(g.favourite ? "Remove from favourites" : "Add to favourites", () -> favourite(g));
        o.accept("Settings for this game", () -> settings(g, false));
        o.accept("Cheats", () -> settings(g, true));
        o.accept("Rename", () -> ask("Name in the library", g.shown(), "OK", s -> { g.name = s.equals(g.title) ? "" : s; g.writeMine(); reload(); }));
        File own = Covers.own(g);
        if (own.isFile()) o.accept("Remove the cover picture", () -> { own.delete(); build(); });
        else o.accept("Choose a cover picture", () -> pick(COVER, Intent.ACTION_OPEN_DOCUMENT, null));
        o.accept("Save files", () -> saves(g));
        o.accept("Compile again", () -> { g.pack().delete(); play(g); });
        o.accept("Export log", () -> { if (g.log().isFile()) pick(EXPORT_LOG, Intent.ACTION_CREATE_DOCUMENT, fileName(g) + "-log.txt"); else say("There is no log yet: play the game first."); });
        o.accept("Remove", () -> remove(g));
        look.dialog().setTitle(g.shown()).setItems(names.toArray(new String[0]), (d, i) -> acts.get(i).run()).show();
    }

    private void saves(Game g) {
        String[] what = {"Import a save", "Export the save", "Earlier saves", "Save chip: " + TYPE_NAMES[chip(g)]};
        look.dialog().setTitle("Save files").setItems(what, (d, i) -> {
            switch (i) {
                case 0: pick(IMPORT_SAVE, Intent.ACTION_OPEN_DOCUMENT, null); break;
                case 1: if (g.save().isFile()) pick(EXPORT_SAVE, Intent.ACTION_CREATE_DOCUMENT, fileName(g) + ".sav"); else say("This game has no save yet."); break;
                case 2: earlier(g); break;
                default: saveType(g);
            }
        }).show();
    }

    private static String fileName(Game g) { return g.shown().replaceAll("[^\\p{L}\\p{N} ._-]", "").trim(); }

    private void earlier(Game g) {
        List<File> all = g.keptSaves();
        if (all.isEmpty()) { say("There are no earlier saves yet. A copy is kept each time you start the game."); return; }
        String[] names = new String[all.size()];
        for (int i = 0; i < names.length; i++) names[i] = all.get(i).getName().replace(".sav", "").replace('.', ':');
        look.dialog().setTitle("Go back to a save").setItems(names, (d, i) ->
            look.dialog().setTitle("Go back to " + names[i] + "?").setMessage("The current save is kept in this list.").setPositiveButton("Go back", (e, w) -> {
                try (InputStream in = Game.open(all.get(i))) { g.replaceSave(in); say("Done. The game starts from that save."); }
                catch (IOException x) { say("That did not work: " + x.getMessage()); }
            }).setNegativeButton("Cancel", null).show()).show();
    }

    private static int chip(Game g) { return Math.max(0, java.util.Arrays.asList(TYPES).indexOf(g.readSaveType())); }
    private void saveType(Game g) {
        look.dialog().setTitle("Save chip").setSingleChoiceItems(TYPE_NAMES, chip(g), (d, i) -> {
            try {
                if (i == 0) Files.deleteIfExists(g.saveType().toPath());
                else Files.write(g.saveType().toPath(), TYPES[i].getBytes(StandardCharsets.US_ASCII));
                Files.deleteIfExists(g.state("auto").toPath());
            } catch (IOException e) { say("Could not store the setting: " + e.getMessage()); }
            d.dismiss();
        }).show();
    }

    private void remove(Game g) {
        look.dialog().setTitle("Remove " + g.shown() + "?").setMessage("This deletes its save and save states from this device too. Export the save first if you want to keep it.")
            .setPositiveButton("Remove", (d, w) -> { g.delete(); reload(); }).setNegativeButton("Cancel", null).show();
    }

    /** Says so when the last game crashed, once, and offers its log. */
    private void afterCrash() {
        long seen = ui.getLong("exitSeen", 0);
        for (ApplicationExitInfo x : getSystemService(ActivityManager.class).getHistoricalProcessExitReasons(getPackageName(), 0, 8)) {
            if (x.getTimestamp() <= seen) break;        // newest first
            if (!String.valueOf(x.getProcessName()).endsWith(":game")) continue;
            int r = x.getReason();
            if (r != ApplicationExitInfo.REASON_CRASH && r != ApplicationExitInfo.REASON_CRASH_NATIVE && r != ApplicationExitInfo.REASON_ANR && r != ApplicationExitInfo.REASON_LOW_MEMORY) continue;
            ui.edit().putLong("exitSeen", x.getTimestamp()).apply();
            Game last = null;
            for (Game g : games) if (last == null || g.log().lastModified() > last.log().lastModified()) last = g;
            if (last == null || !last.log().isFile()) return;
            Game g = last;
            String why = r == ApplicationExitInfo.REASON_LOW_MEMORY ? "Android closed it to free memory." : r == ApplicationExitInfo.REASON_ANR ? "It stopped responding." : "It crashed.";
            look.dialog().setTitle(g.shown() + " stopped").setMessage(why + " The log says where. Your save is as the game last wrote it.")
                .setPositiveButton("Export log", (d, w) -> { picked = g; pick(EXPORT_LOG, Intent.ACTION_CREATE_DOCUMENT, fileName(g) + "-log.txt"); }).setNegativeButton("Close", null).show();
            return;
        }
    }

    // ---- files coming and going ----

    private void pick(int request, String action, String name) {
        Intent i = new Intent(action).addCategory(Intent.CATEGORY_OPENABLE).setType(request == COVER ? "image/*" : name == null ? "*/*" : "application/octet-stream");
        if (name != null) i.putExtra(Intent.EXTRA_TITLE, name);
        if (request == ADD) i.putExtra(Intent.EXTRA_ALLOW_MULTIPLE, true);
        try { startActivityForResult(i, request); } catch (android.content.ActivityNotFoundException e) { say("This device has no file picker."); }
    }

    /** A ROM another app opens this one with (a launcher for games, a file manager): added if it is new, then played. */
    private void openGiven(Intent i) {
        Uri u = i == null || !Intent.ACTION_VIEW.equals(i.getAction()) ? null : i.getData();
        if (u == null) return;
        setIntent(new Intent());
        say("Opening the game…");
        new Thread(() -> {
            try {
                String name = nameOf(u);
                Game g = null;
                if (name == null || !name.toLowerCase(Locale.ROOT).endsWith(".zip")) try (InputStream in = getContentResolver().openInputStream(u)) { g = Game.find(this, in); }
                if (g == null) try (InputStream in = getContentResolver().openInputStream(u)) { g = Game.add(this, in, name); }
                Game got = g;
                got.readBanner();
                got.readMine();
                runOnUiThread(() -> { if (!isDestroyed()) startActivity(new Intent(this, GameActivity.class).putExtra("dir", got.dir.getPath()).putExtra("title", got.shown())); });
            } catch (IOException | RuntimeException e) { runOnUiThread(() -> say("That did not work: " + e.getMessage())); }
        }).start();
    }

    private static final class Found { Uri uri; String name; long size; }

    /** Looks through a folder for games that are not here yet, says how much that is, and copies them. */
    private void addFolder(Uri tree) {
        if (busy) return;
        busy = true;
        say("Looking through the folder…");
        new Thread(() -> {
            List<Found> all = new ArrayList<>();
            String bad = null;
            int here = 0;
            try {
                ArrayDeque<String> dirs = new ArrayDeque<>();
                dirs.add(DocumentsContract.getTreeDocumentId(tree));
                for (int n = 0; !dirs.isEmpty() && n < 2000; n++) {
                    Uri in = DocumentsContract.buildChildDocumentsUriUsingTree(tree, dirs.poll());
                    try (Cursor c = getContentResolver().query(in, new String[]{DocumentsContract.Document.COLUMN_DOCUMENT_ID, DocumentsContract.Document.COLUMN_DISPLAY_NAME, DocumentsContract.Document.COLUMN_MIME_TYPE, DocumentsContract.Document.COLUMN_SIZE}, null, null, null)) {
                        while (c != null && c.moveToNext()) {
                            String name = String.valueOf(c.getString(1)), low = name.toLowerCase(Locale.ROOT);
                            if (DocumentsContract.Document.MIME_TYPE_DIR.equals(c.getString(2))) { dirs.add(c.getString(0)); continue; }
                            if (!low.endsWith(".nds") && !low.endsWith(".zip")) continue;
                            Found f = new Found();
                            f.uri = DocumentsContract.buildDocumentUriUsingTree(tree, c.getString(0)); f.name = name; f.size = c.getLong(3);
                            if (low.endsWith(".nds")) try (InputStream s = getContentResolver().openInputStream(f.uri)) { if (Game.find(this, s) != null) { here++; continue; } }
                            all.add(f);
                        }
                    }
                }
            } catch (IOException | RuntimeException e) { bad = e.getMessage(); }
            String why = bad;
            int had = here;
            runOnUiThread(() -> {
                busy = false;
                if (isDestroyed()) return;
                if (all.isEmpty()) { say(why != null ? "That did not work: " + why : had > 0 ? "All its games are here already." : "There are no .nds or .zip files in it."); return; }
                long size = 0;
                for (Found f : all) size += f.size;
                look.dialog().setTitle(all.size() == 1 ? "Add 1 game?" : "Add " + all.size() + " games?").setMessage("Copying them takes " + (size >> 20) + " MB of storage. The files in the folder stay where they are.")
                    .setPositiveButton("Add", (d, w) -> { List<Uri> u = new ArrayList<>(); for (Found f : all) u.add(f.uri); addAll(u); }).setNegativeButton("Cancel", null).show();
            });
        }).start();
    }

    private void addAll(List<Uri> uris) {
        AlertDialog d = look.dialog().setTitle("Adding games").setMessage("1 of " + uris.size()).setCancelable(false).create();
        d.show();
        new Thread(() -> {
            int ok = 0;
            String bad = null;
            for (int i = 0; i < uris.size(); i++) {
                int n = i + 1;
                runOnUiThread(() -> d.setMessage(n + " of " + uris.size()));
                String name = null;
                try { name = nameOf(uris.get(i)); try (InputStream in = getContentResolver().openInputStream(uris.get(i))) { Game.add(this, in, name); } ok++; }
                catch (IOException | RuntimeException e) { bad = (name == null ? "A file" : name) + ": " + e.getMessage(); }
            }
            int good = ok;
            String why = bad;
            runOnUiThread(() -> {
                if (isDestroyed()) return;
                d.dismiss();
                if (why != null) look.dialog().setTitle(good + " of " + uris.size() + " added").setMessage(why).setPositiveButton("Close", null).show();
                reload();
            });
        }).start();
    }

    @Override protected void onActivityResult(int request, int result, Intent data) {
        super.onActivityResult(request, result, data);
        if (request == SETTINGS) { if ((result == RESULT_OK || result == SettingsActivity.RESULT_FOLDER) && data != null && data.getData() != null) addFolder(data.getData()); return; }
        if (result != RESULT_OK || data == null) return;
        List<Uri> uris = new ArrayList<>();
        if (data.getClipData() != null) for (int i = 0; i < data.getClipData().getItemCount(); i++) uris.add(data.getClipData().getItemAt(i).getUri());
        else if (data.getData() != null) uris.add(data.getData());
        if (uris.isEmpty()) return;
        if (look == null) look = new Look(this, settings.get("theme"));
        if (request == ADD) { addAll(uris); return; }
        Game g = picked;
        if (g == null) return;
        Uri u = uris.get(0);
        new Thread(() -> {
            String msg;
            try {
                if (request == IMPORT_SAVE) {
                    try (InputStream in = getContentResolver().openInputStream(u)) { g.replaceSave(in); }
                    msg = "Save imported.";
                } else if (request == COVER) {
                    Bitmap b;
                    try (InputStream in = getContentResolver().openInputStream(u)) { b = BitmapFactory.decodeStream(in); }
                    if (b == null) throw new IOException("this is not a picture");
                    int w = Math.min(640, b.getWidth());
                    Game.writePicture(Covers.own(g), Bitmap.createScaledBitmap(b, w, Math.max(1, b.getHeight() * w / b.getWidth()), true));
                    msg = null;
                } else {
                    try (OutputStream out = getContentResolver().openOutputStream(u, "wt")) {
                        for (File f : request == EXPORT_LOG ? new File[]{g.log(), g.lastLog()} : new File[]{g.save()}) {
                            if (!f.isFile()) continue;
                            if (f.equals(g.lastLog())) out.write("\n\n======== the run before ========\n".getBytes(StandardCharsets.UTF_8));
                            try (InputStream in = Game.open(f)) { Game.copy(in, out); }
                        }
                    }
                    msg = "Exported.";
                }
            } catch (IOException | RuntimeException e) { msg = "That did not work: " + e.getMessage(); }
            String m = msg;
            runOnUiThread(() -> { if (m != null) say(m); if (!isDestroyed()) reload(); });
        }).start();
    }

    private String nameOf(Uri u) {
        if ("file".equals(u.getScheme())) return u.getLastPathSegment();
        try (Cursor c = getContentResolver().query(u, new String[]{OpenableColumns.DISPLAY_NAME}, null, null, null)) {
            return c != null && c.moveToFirst() ? c.getString(0) : null;
        }
    }
}
