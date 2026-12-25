package dev.twinnative;

import android.content.Context;
import android.net.Uri;
import android.os.Environment;
import android.provider.DocumentsContract;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.nio.file.Files;
import java.security.MessageDigest;
import java.security.NoSuchAlgorithmException;
import java.util.ArrayList;
import java.util.List;
import java.util.function.Consumer;

/**
 * Where the games' folders are: inside the app, or in a folder the player chose. The machine works with plain files, so a chosen folder needs
 * Android's "All files access"; the app uses it for nothing else.
 */
final class Place {
    private Place() {}

    static File inside(Context c) { return new File(c.getFilesDir(), "games"); }
    static File now(Context c) { String p = Settings.app(c).get("place"); return p.isEmpty() ? inside(c) : new File(p); }
    static boolean chosen(Context c) { return !Settings.app(c).get("place").isEmpty(); }
    /** False when the chosen folder is gone: an SD card taken out, or the access taken back. */
    static boolean reachable(Context c) { return !chosen(c) || (Environment.isExternalStorageManager() && now(c).isDirectory()); }

    /** The path of a folder from Android's picker, or null when it isn't on the device's storage or an SD card. */
    static File path(Uri tree) {
        if (!"com.android.externalstorage.documents".equals(tree.getAuthority())) return null;
        String id = DocumentsContract.getTreeDocumentId(tree);
        int k = id.indexOf(':');
        if (k < 0) return null;
        String volume = id.substring(0, k), rest = id.substring(k + 1);
        if (rest.contains("..")) return null;
        File shared = Environment.getExternalStorageDirectory();
        File base = volume.equals("primary") ? shared : volume.equals("home") ? new File(shared, "Documents") : volume.matches("[0-9A-Fa-f]{4}-[0-9A-Fa-f]{4}") ? new File("/storage", volume) : null;
        return base == null ? null : rest.isEmpty() ? base : new File(base, rest);
    }

    private static boolean isGame(File d) { return d.isDirectory() && d.getName().matches("[A-Za-z0-9_]{4}-[0-9a-f]{4}"); }
    static List<File> games(File root) {
        List<File> out = new ArrayList<>();
        File[] all = root.listFiles();
        if (all != null) for (File d : all) if (isGame(d)) out.add(d);
        return out;
    }
    /** The chosen folder itself when it is empty or ours already, otherwise a folder TwinNative in it: the games' folders don't mix with other files. */
    static File within(File chosen) {
        String[] have = chosen.list();
        return have == null || have.length == 0 || chosen.getName().equals("TwinNative") || !games(chosen).isEmpty() ? chosen : new File(chosen, "TwinNative");
    }

    static long size(File f) {
        File[] fs = f.listFiles();
        if (fs == null) return f.length();
        long n = 0;
        for (File x : fs) n += size(x);
        return n;
    }

    /**
     * Moves every game to another place and makes that the place from now on. Nothing is deleted before all is copied and the setting stored, so
     * whatever goes wrong, the games are where the app looks for them. Games that are there already are left as they are, both of them:
     * returns their number.
     */
    static int move(Context c, File to, Consumer<String> says) throws IOException {
        File from = now(c);
        String a = from.getCanonicalPath(), b = to.getCanonicalPath();
        if (a.equals(b)) return 0;
        if ((b + "/").startsWith(a + "/") || (a + "/").startsWith(b + "/") && !b.equals(inside(c).getCanonicalPath())) throw new IOException("one folder is inside the other");
        if (!to.isDirectory() && !to.mkdirs()) throw new IOException("the folder cannot be made");
        File probe = new File(to, "writable.tmp");
        Files.write(probe.toPath(), new byte[1]);
        Files.delete(probe.toPath());
        List<File> move = new ArrayList<>();
        int stay = 0;
        long need = 0;
        for (File g : games(from)) if (new File(to, g.getName()).exists()) stay++; else { move.add(g); need += size(g); }
        if (to.getUsableSpace() < need + (16 << 20)) throw new IOException("it needs " + ((need >> 20) + 16) + " MB, and " + (to.getUsableSpace() >> 20) + " MB are free there");
        if (!to.equals(inside(c))) { File quiet = new File(to, ".nomedia"); if (!quiet.exists()) Files.write(quiet.toPath(), new byte[0]); }     // the pictures stay out of the gallery
        List<File> made = new ArrayList<>();
        try {
            for (int i = 0; i < move.size(); i++) {
                says.accept(i + 1 + " of " + move.size());
                File part = new File(to, move.get(i).getName() + ".moving"), done = new File(to, move.get(i).getName());
                Game.delete(part);
                made.add(part);
                copy(move.get(i), part);
                if (!part.renameTo(done)) throw new IOException("a folder cannot be renamed");
                made.set(i, done);
            }
            Settings s = Settings.app(c);
            s.set("place", to.equals(inside(c)) ? null : to.getPath());
            if (!now(c).equals(to)) throw new IOException("the setting was not stored");
        } catch (IOException | RuntimeException e) {
            for (File f : made) Game.delete(f);
            throw e;
        }
        for (File g : move) Game.delete(g);
        return stay;
    }
    private static void copy(File from, File to) throws IOException {
        if (from.isDirectory()) {
            if (!to.isDirectory() && !to.mkdirs()) throw new IOException("a folder cannot be made");
            File[] fs = from.listFiles();
            if (fs == null) throw new IOException("a folder cannot be read");
            for (File f : fs) copy(f, new File(to, f.getName()));
            return;
        }
        try (InputStream in = new FileInputStream(from); FileOutputStream out = new FileOutputStream(to)) { Game.copy(in, out); out.getFD().sync(); }
        if (to.length() != from.length()) throw new IOException("a file was not copied whole");
    }

    // ---- compiled code in a folder other apps can write to ----
    // It is run as it is, so it must be what this app wrote: its digest is kept inside the app.

    private static File note(Context c, Game g) { return new File(c.getFilesDir(), "compiled/" + g.dir.getName() + ".txt"); }
    private static String digest(File f) throws IOException {
        try (InputStream in = new FileInputStream(f)) {
            MessageDigest d = MessageDigest.getInstance("SHA-256");
            Game.copy(in, new OutputStream() {
                @Override public void write(int b) { d.update((byte) b); }
                @Override public void write(byte[] b, int at, int n) { d.update(b, at, n); }
            });
            return new java.math.BigInteger(1, d.digest()).toString(16);
        } catch (NoSuchAlgorithmException e) { throw new IOException(e); }
    }
    static boolean ownCode(Context c, Game g) {
        if (!chosen(c)) return true;
        try { return note(c, g).isFile() && Files.readAllLines(note(c, g).toPath()).get(0).equals(digest(g.pack())); } catch (IOException | RuntimeException e) { return false; }
    }
    static void compiled(Context c, Game g) {
        try {
            File n = note(c, g);
            if (chosen(c) && (n.getParentFile().isDirectory() || n.getParentFile().mkdirs())) Files.write(n.toPath(), digest(g.pack()).getBytes(java.nio.charset.StandardCharsets.US_ASCII));
        } catch (IOException e) { android.util.Log.w("TwinNative", "the compiled code is not noted", e); }
    }
}
