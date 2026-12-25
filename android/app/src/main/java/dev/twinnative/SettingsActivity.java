package dev.twinnative;

import android.app.Activity;
import android.content.Intent;
import android.net.Uri;
import android.os.Bundle;
import android.os.Environment;
import android.view.View;
import android.widget.Toast;
import java.io.File;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;

/** The settings of the app, or with "dir" of one game; with "cheats" the game's codes. */
public final class SettingsActivity extends Activity {
    private static final int FOLDER = 1, BACKUP = 2, RESTORE = 3, ACCESS = 4, PLACE = 5, SHADER = 6;
    static final int RESULT_FOLDER = RESULT_FIRST_USER;

    private Settings all;
    private String theme;

    @Override protected void onCreate(Bundle b) { super.onCreate(b); all = Settings.app(this); show(null); }

    private void show(String section) {
        theme = all.get("theme");
        Look look = new Look(this, theme);
        String dir = getIntent().getStringExtra("dir"), title = getIntent().getStringExtra("title");
        Game g = dir == null ? null : new Game(new File(dir));
        View page;
        if (g != null && getIntent().getBooleanExtra("cheats", false)) page = new CheatsView(look, g, () -> { });
        else {
            SettingsView v = new SettingsView(look, g == null ? "Settings" : title, all, g == null ? null : new Settings(g.settings(), all), false, () -> { if (!all.get("theme").equals(theme)) show("General"); }, g == null ? this::act : null);
            if (section != null) v.go(section);
            page = v;
        }
        page.setBackgroundColor(look.back);
        page.setFitsSystemWindows(true);
        getWindow().getDecorView().setBackgroundColor(look.back);
        LibraryActivity.bars(getWindow(), look);
        setContentView(page);
        Look.first(page);
    }

    private void act(String what) {
        switch (what) {
            case "place": place(); break;
            case "shader": pick(new Intent(Intent.ACTION_OPEN_DOCUMENT).addCategory(Intent.CATEGORY_OPENABLE).setType("*/*"), SHADER); break;
            case "folder": pick(new Intent(Intent.ACTION_OPEN_DOCUMENT_TREE), FOLDER); break;
            case "backup": pick(new Intent(Intent.ACTION_CREATE_DOCUMENT).addCategory(Intent.CATEGORY_OPENABLE).setType("application/zip").putExtra(Intent.EXTRA_TITLE, "TwinNative-backup.zip"), BACKUP); break;
            case "restore": pick(new Intent(Intent.ACTION_OPEN_DOCUMENT).addCategory(Intent.CATEGORY_OPENABLE).setType("*/*"), RESTORE); break;
            case "reset":
                new Look(this, theme).dialog().setTitle("Reset all settings?").setPositiveButton("Reset", (d, w) -> { all.reset(); show("Data"); }).setNegativeButton("Cancel", null).show();
                break;
            default: {
                String v;
                try { v = getPackageManager().getPackageInfo(getPackageName(), 0).versionName; } catch (android.content.pm.PackageManager.NameNotFoundException e) { v = "?"; }
                new Look(this, theme).dialog().setTitle("TwinNative " + v).setMessage("Compiles your own DS games for this device's processor and runs them.\n\nMIT licence. The runtime is based on dsnative. Not connected with Nintendo.").setPositiveButton("Close", null).show();
            }
        }
    }
    @Override public boolean dispatchKeyEvent(android.view.KeyEvent e) {
        int k = Look.plain(e.getKeyCode());
        return super.dispatchKeyEvent(k == e.getKeyCode() ? e : Look.as(k, e));
    }

    // ---- where the games are kept ----

    /** Android's page where the player allows this app to use folders outside its own. */
    static void access(Activity a) {
        try { a.startActivityForResult(new Intent(android.provider.Settings.ACTION_MANAGE_APP_ALL_FILES_ACCESS_PERMISSION, Uri.fromParts("package", a.getPackageName(), null)), ACCESS); }
        catch (android.content.ActivityNotFoundException e) { a.startActivityForResult(new Intent(android.provider.Settings.ACTION_MANAGE_ALL_FILES_ACCESS_PERMISSION), ACCESS); }
    }

    private void place() {
        android.app.AlertDialog.Builder b = new Look(this, theme).dialog().setTitle("Where games are kept")
            .setMessage("Now: " + (Place.chosen(this) ? Place.now(this).getPath() : "inside the app") + "\n\nEach game has a folder there with its compiled code, saves, save states, cheats and the copy of the game. In a folder of your own you can reach these files, and they stay when the app is removed.")
            .setPositiveButton("Choose a folder", (d, w) -> {
                if (Environment.isExternalStorageManager()) pick(new Intent(Intent.ACTION_OPEN_DOCUMENT_TREE), PLACE);
                else new Look(this, theme).dialog().setTitle("Allow access first").setMessage("Android only lets the app use a folder of yours with “All files access”. Turn it on for TwinNative on the next page, then come back.")
                    .setPositiveButton("Open the page", (x, y) -> access(this)).setNegativeButton("Cancel", null).show();
            }).setNegativeButton("Close", null);
        if (Place.chosen(this)) b.setNeutralButton("Back inside the app", (d, w) -> confirmMove(Place.inside(this)));
        b.show();
    }

    private void confirmMove(File to) {
        if (!Place.reachable(this)) {       // nothing can be moved from there: only look elsewhere
            new Look(this, theme).dialog().setTitle("The old folder can't be reached").setMessage("Its games can't be moved. TwinNative can leave them there and use " + (to.equals(Place.inside(this)) ? "the space inside the app" : to.getPath()) + " from now on.")
                .setPositiveButton("Use it", (d, w) -> { if (to.isDirectory() || to.mkdirs()) { all.set("place", to.equals(Place.inside(this)) ? null : to.getPath()); show("Data"); } else say("The folder cannot be made."); }).setNegativeButton("Cancel", null).show();
            return;
        }
        if (to.equals(Place.now(this))) { say("The games are there already."); return; }
        new Thread(() -> {
            int n = Place.games(Place.now(this)).size(), there = Place.games(to).size();
            long mb = Place.size(Place.now(this)) >> 20;
            runOnUiThread(() -> { if (!isDestroyed()) new Look(this, theme).dialog().setTitle(n == 0 ? "Use this folder?" : n == 1 ? "Move 1 game?" : "Move " + n + " games?")
                .setMessage((to.equals(Place.inside(this)) ? "Inside the app" : to.getPath()) + (n > 0 ? "\n\n" + mb + " MB with their saves and compiled code." : "") + (there > 0 ? "\n\nThe folder already has " + there + (there == 1 ? " game" : " games") + ", which will be in the library too." : ""))
                .setPositiveButton(n == 0 ? "Use it" : "Move", (d, w) -> move(to)).setNegativeButton("Cancel", null).show(); });
        }).start();
    }

    private void move(File to) {
        android.app.AlertDialog wait = new Look(this, theme).dialog().setTitle("Moving the games").setMessage("Keep the app open.").setCancelable(false).create();
        wait.show();
        getWindow().addFlags(android.view.WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        new Thread(() -> {
            String bad = null;
            int stay = 0;
            try { stay = Place.move(this, to, s -> runOnUiThread(() -> wait.setMessage(s + "\n\nKeep the app open."))); }
            catch (IOException | RuntimeException e) { bad = String.valueOf(e.getMessage()); }
            String why = bad;
            int left = stay;
            runOnUiThread(() -> {
                if (isDestroyed()) return;
                wait.dismiss();
                all.load();
                show("Data");
                if (why != null) new Look(this, theme).dialog().setTitle("Nothing was moved").setMessage("The games are where they were: " + why + ".").setPositiveButton("Close", null).show();
                else if (left > 0) new Look(this, theme).dialog().setTitle("Moved, except " + left).setMessage("The new folder already had " + (left == 1 ? "one of the games" : left + " of the games") + ". Its version is used now, and the other one was left in the old place.").setPositiveButton("Close", null).show();
                else say("Done.");
            });
        }).start();
    }

    private void pick(Intent i, int request) { try { startActivityForResult(i, request); } catch (android.content.ActivityNotFoundException e) { say("This device has no file picker."); } }
    private void say(String s) { Toast.makeText(this, s, Toast.LENGTH_LONG).show(); }

    @Override protected void onActivityResult(int request, int result, Intent data) {
        super.onActivityResult(request, result, data);
        if (request == ACCESS) { if (Environment.isExternalStorageManager()) pick(new Intent(Intent.ACTION_OPEN_DOCUMENT_TREE), PLACE); else say("The access is still off."); return; }
        if (result != RESULT_OK || data == null || data.getData() == null) return;
        Uri u = data.getData();
        if (request == FOLDER) {
            try { getContentResolver().takePersistableUriPermission(u, Intent.FLAG_GRANT_READ_URI_PERMISSION); } catch (SecurityException ignored) { }      // else it ends with this page
            setResult(RESULT_FOLDER, new Intent().setData(u)); finish();        // the library shows how it goes
            return;
        }
        if (request == PLACE) {
            File f = Place.path(u);
            if (f == null) say("This folder isn't on the device's storage or an SD card."); else confirmMove(Place.within(f));
            return;
        }
        new Thread(() -> {
            String m;
            try {
                if (request == SHADER) {
                    java.io.ByteArrayOutputStream b = new java.io.ByteArrayOutputStream();
                    try (InputStream in = getContentResolver().openInputStream(u)) { byte[] part = new byte[8192]; for (int n; (n = in.read(part)) > 0; ) { b.write(part, 0, n); if (b.size() > 200000) throw new IOException("the file is too large for a shader"); } }
                    String text = b.toString("UTF-8");
                    if (!text.contains("mainImage") && !text.matches("(?s).*\\bvec3\\s+effect\\s*\\(.*")) throw new IOException("it has neither mainImage nor vec3 effect(vec2 uv)");
                    java.nio.file.Files.write(Settings.ownEffectFile(this).toPath(), b.toByteArray());
                    m = "Kept. Choose it under Graphics, Screen shader.";
                } else if (request == BACKUP) { try (OutputStream out = getContentResolver().openOutputStream(u, "wt")) { Game.backup(this, out); } m = "Backed up."; }
                else { int n; try (InputStream in = getContentResolver().openInputStream(u)) { n = Game.restore(this, in); } m = "Restored " + n + (n == 1 ? " game's" : " games'") + " saves and settings."; }
            } catch (IOException | RuntimeException e) { m = "That did not work: " + e.getMessage(); }
            String s = m;
            runOnUiThread(() -> { say(s); if (!isDestroyed()) { all.load(); show("Data"); } });
        }).start();
    }
}
