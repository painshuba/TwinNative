package dev.twinnative;

import android.app.Activity;
import android.content.Intent;
import android.net.Uri;
import android.os.Bundle;
import android.view.View;
import android.widget.Toast;
import java.io.File;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;

/** The settings of the app, or with "dir" of one game; with "cheats" the game's codes. */
public final class SettingsActivity extends Activity {
    private static final int FOLDER = 1, BACKUP = 2, RESTORE = 3;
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
    }

    private void act(String what) {
        switch (what) {
            case "folder": pick(new Intent(Intent.ACTION_OPEN_DOCUMENT_TREE), FOLDER); break;
            case "backup": pick(new Intent(Intent.ACTION_CREATE_DOCUMENT).addCategory(Intent.CATEGORY_OPENABLE).setType("application/zip").putExtra(Intent.EXTRA_TITLE, "TwinNative-backup.zip"), BACKUP); break;
            case "restore": pick(new Intent(Intent.ACTION_OPEN_DOCUMENT).addCategory(Intent.CATEGORY_OPENABLE).setType("*/*"), RESTORE); break;
            case "reset":
                new Look(this, theme).dialog().setTitle("Reset all settings?").setPositiveButton("Reset", (d, w) -> { all.file.delete(); all.load(); show("Data"); }).setNegativeButton("Cancel", null).show();
                break;
            default: {
                String v;
                try { v = getPackageManager().getPackageInfo(getPackageName(), 0).versionName; } catch (android.content.pm.PackageManager.NameNotFoundException e) { v = "?"; }
                new Look(this, theme).dialog().setTitle("TwinNative " + v).setMessage("Compiles your own DS games for this device's processor and runs them.\n\nMIT licence. The runtime is based on dsnative. Not connected with Nintendo.").setPositiveButton("Close", null).show();
            }
        }
    }
    private void pick(Intent i, int request) { try { startActivityForResult(i, request); } catch (android.content.ActivityNotFoundException e) { say("This device has no file picker."); } }
    private void say(String s) { Toast.makeText(this, s, Toast.LENGTH_LONG).show(); }

    @Override protected void onActivityResult(int request, int result, Intent data) {
        super.onActivityResult(request, result, data);
        if (result != RESULT_OK || data == null || data.getData() == null) return;
        Uri u = data.getData();
        if (request == FOLDER) {
            try { getContentResolver().takePersistableUriPermission(u, Intent.FLAG_GRANT_READ_URI_PERMISSION); } catch (SecurityException ignored) { }      // else it ends with this page
            setResult(RESULT_FOLDER, new Intent().setData(u)); finish();        // the library shows how it goes
            return;
        }
        new Thread(() -> {
            String m;
            try {
                if (request == BACKUP) { try (OutputStream out = getContentResolver().openOutputStream(u, "wt")) { Game.backup(this, out); } m = "Backed up."; }
                else { int n; try (InputStream in = getContentResolver().openInputStream(u)) { n = Game.restore(this, in); } m = "Restored " + n + (n == 1 ? " game's" : " games'") + " saves and settings."; }
            } catch (IOException | RuntimeException e) { m = "That did not work: " + e.getMessage(); }
            String s = m;
            runOnUiThread(() -> { say(s); if (!isDestroyed()) { all.load(); show("Data"); } });
        }).start();
    }
}
