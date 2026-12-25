package dev.twinnative;

import android.content.Context;
import android.graphics.Bitmap;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.io.RandomAccessFile;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.util.ArrayList;
import java.util.LinkedHashSet;
import java.util.List;
import java.util.Properties;
import java.util.Set;
import java.util.zip.ZipEntry;
import java.util.zip.ZipInputStream;

/** One game's folder in the app's private storage: the ROM, its compiled code, the save and what was learned about it. */
final class Game {
    final File dir;
    String title = "", code = "";
    Bitmap icon;
    String name = "";           // the player's own, or empty
    boolean favourite;
    long last, seconds;         // when it was last played, and for how long in all

    Game(File dir) { this.dir = dir; }

    File rom() { return new File(dir, "game.nds"); }
    File pack() { return new File(dir, "game.twp"); }
    File save() { return new File(dir, "game.sav"); }
    File saveType() { return new File(dir, "savetype.txt"); }
    File missed() { return new File(dir, "missed.txt"); }       // written while playing
    File learned() { return new File(dir, "learned.txt"); }     // every address ever missed, once
    File log() { return new File(dir, "log.txt"); }

    File lastLog() { return new File(dir, "log-before.txt"); }  // the run before: the one that crashed, once the game was started again
    File settings() { return new File(dir, "settings.txt"); }
    File cheatFile() { return new File(dir, "cheats.txt"); }
    File shot() { return new File(dir, "screen.png"); }         // both screens as the player last saw them
    File state(String slot) { return new File(dir, "states/" + slot + ".tws"); }       // 1 to 8, quick, auto
    File stateShot(String slot) { return new File(dir, "states/" + slot + ".png"); }
    private File mine() { return new File(dir, "mine.txt"); }   // name and favourite: written by the library
    private File played() { return new File(dir, "played.txt"); }       // written by the running game

    String shown() { return name.isEmpty() ? title : name; }

    private static Properties read(File f) {
        Properties p = new Properties();
        if (f.isFile()) try (InputStream in = new FileInputStream(f)) { p.load(in); } catch (IOException | IllegalArgumentException ignored) { }
        return p;
    }
    /** In one step: a file is never half written. */
    private static void write(File f, byte[] b) throws IOException {
        File tmp = new File(f.getPath() + ".tmp");
        Files.write(tmp.toPath(), b);
        Files.move(tmp.toPath(), f.toPath(), java.nio.file.StandardCopyOption.REPLACE_EXISTING);
    }
    private static void write(File f, Properties p) {
        java.io.ByteArrayOutputStream b = new java.io.ByteArrayOutputStream();
        try { p.store(b, null); write(f, b.toByteArray()); } catch (IOException e) { android.util.Log.w("TwinNative", "not stored: " + f.getName(), e); }
    }
    void readMine() {
        Properties m = read(mine()), p = read(played());
        name = m.getProperty("name", "");
        favourite = "1".equals(m.getProperty("favourite"));
        try { last = Long.parseLong(p.getProperty("last", "0")); seconds = Long.parseLong(p.getProperty("seconds", "0")); } catch (NumberFormatException e) { last = seconds = 0; }
    }
    void writeMine() { Properties m = new Properties(); m.setProperty("name", name); m.setProperty("favourite", favourite ? "1" : "0"); write(mine(), m); }
    void addPlayed(long more) {
        readMine();
        Properties p = new Properties();
        p.setProperty("last", String.valueOf(System.currentTimeMillis())); p.setProperty("seconds", String.valueOf(seconds + more));
        write(played(), p);
    }

    /** One cheat code. */
    static final class Cheat {
        String name; boolean on; String code;
        Cheat(String name, boolean on, String code) { this.name = name; this.on = on; this.code = code; }
    }
    /** The file: "[x] name" or "[ ] name", then the code's lines. */
    List<Cheat> cheats() {
        List<Cheat> out = new ArrayList<>();
        if (cheatFile().isFile()) try {
            for (String l : Files.readAllLines(cheatFile().toPath())) {
                if (l.startsWith("[x] ") || l.startsWith("[ ] ")) out.add(new Cheat(l.substring(4), l.charAt(1) == 'x', ""));
                else if (!out.isEmpty() && !l.trim().isEmpty()) out.get(out.size() - 1).code += l.trim() + "\n";
            }
        } catch (IOException ignored) { }
        return out;
    }
    void writeCheats(List<Cheat> all) {
        StringBuilder b = new StringBuilder();
        for (Cheat c : all) b.append(c.on ? "[x] " : "[ ] ").append(c.name.replace('\n', ' ')).append('\n').append(c.code.trim()).append("\n");
        try { write(cheatFile(), b.toString().getBytes(StandardCharsets.UTF_8)); } catch (IOException e) { android.util.Log.w("TwinNative", "cheats not stored", e); }
    }
    /** Pairs of eight hex digits and nothing half: what the runtime takes (runtime/cheat.c). Null when it isn't a code. */
    static String cleanCode(String s) {
        List<String> w = new ArrayList<>();
        for (String x : s.split("[^0-9A-Za-z]+")) { if (x.isEmpty()) continue; if (!x.matches("[0-9A-Fa-f]{8}")) return null; w.add(x.toUpperCase(java.util.Locale.ROOT)); }
        if (w.isEmpty() || w.size() % 2 != 0) return null;
        StringBuilder b = new StringBuilder();
        for (int i = 0; i < w.size(); i += 2) b.append(w.get(i)).append(' ').append(w.get(i + 1)).append('\n');
        return b.toString().trim();
    }

    static void writePicture(File f, Bitmap b) {
        try {
            File d = f.getParentFile();
            if (!d.isDirectory() && !d.mkdirs()) return;
            java.io.ByteArrayOutputStream o = new java.io.ByteArrayOutputStream();
            b.compress(Bitmap.CompressFormat.PNG, 100, o);
            write(f, o.toByteArray());
        } catch (IOException e) { android.util.Log.w("TwinNative", "a picture was not stored", e); }
    }

    // ---- backup: everything of the games but the games ----

    private static final Set<String> BACKED = Set.of("game.sav", "savetype.txt", "learned.txt", "settings.txt", "cheats.txt", "mine.txt", "played.txt", "screen.png", "cover.png");

    static void backup(Context c, OutputStream out) throws IOException {
        java.util.zip.ZipOutputStream z = new java.util.zip.ZipOutputStream(out);
        put(z, "settings.txt", new File(c.getFilesDir(), "settings.txt"));
        File[] dirs = root(c).listFiles();
        if (dirs != null) for (File d : dirs) {
            for (String n : BACKED) put(z, "games/" + d.getName() + "/" + n, new File(d, n));
            File[] st = new File(d, "states").listFiles();
            if (st != null) for (File f : st) if (!f.getName().endsWith(".tmp")) put(z, "games/" + d.getName() + "/states/" + f.getName(), f);
        }
        z.finish();
    }
    private static void put(java.util.zip.ZipOutputStream z, String name, File f) throws IOException {
        if (!f.isFile()) return;
        z.putNextEntry(new ZipEntry(name));
        try (InputStream in = new FileInputStream(f)) { copy(in, z); }
        z.closeEntry();
    }
    /** How many games it had something for. A game that isn't here finds its save when it is added. */
    static int restore(Context c, InputStream in) throws IOException {
        ZipInputStream z = new ZipInputStream(in);
        Set<String> seen = new LinkedHashSet<>();
        boolean any = false;
        for (ZipEntry e; (e = z.getNextEntry()) != null; ) {
            String n = e.getName();
            if (n.equals("settings.txt")) {            // where the games are is this device's own matter
                String place = Settings.app(c).get("place");
                write(new File(c.getFilesDir(), n), all(z));
                Settings.app(c).set("place", place.isEmpty() ? null : place);
                any = true;
                continue;
            }
            java.util.regex.Matcher m = java.util.regex.Pattern.compile("games/([A-Za-z0-9_-]+)/(states/)?([a-z0-9]+\\.[a-z]+)").matcher(n);        // nothing that could name a place elsewhere
            if (!m.matches() || !(m.group(2) == null ? BACKED.contains(m.group(3)) : m.group(3).matches("([1-8]|quick|auto)\\.(tws|png)"))) continue;
            Game g = new Game(new File(root(c), m.group(1)));
            File to = new File(g.dir, (m.group(2) == null ? "" : "states/") + m.group(3));
            if (!to.getParentFile().isDirectory() && !to.getParentFile().mkdirs()) throw new IOException("no storage for the games");
            if (m.group(3).equals("game.sav")) g.keepSave();
            write(to, all(z));
            seen.add(m.group(1));
            any = true;
        }
        if (!any) throw new IOException("this is not a backup of TwinNative");
        return seen.size();
    }
    private static byte[] all(InputStream in) throws IOException { java.io.ByteArrayOutputStream b = new java.io.ByteArrayOutputStream(); copy(in, b); return b.toByteArray(); }

    File kept() { return new File(dir, "saves"); }
    private static final int KEEP = 15;

    /** Earlier saves, newest first; the names are their times. */
    List<File> keptSaves() {
        File[] fs = kept().listFiles((d, n) -> n.endsWith(".sav"));
        List<File> out = new ArrayList<>(fs == null ? List.of() : java.util.Arrays.asList(fs));
        out.sort((a, b) -> b.getName().compareTo(a.getName()));
        return out;
    }

    /** Keeps a copy of the save when it changed since the last copy. Called before anything that could harm it: a run, an import, a restore. */
    void keepSave() throws IOException {
        if (!save().isFile()) return;
        byte[] now = Files.readAllBytes(save().toPath());
        List<File> have = keptSaves();
        if (!have.isEmpty() && java.util.Arrays.equals(now, Files.readAllBytes(have.get(0).toPath()))) return;
        if (!kept().isDirectory() && !kept().mkdirs()) throw new IOException("no storage for a copy of the save");
        String name = java.time.LocalDateTime.now().format(java.time.format.DateTimeFormatter.ofPattern("yyyy-MM-dd HH.mm.ss", java.util.Locale.ROOT));
        File tmp = new File(kept(), "copy.tmp");
        Files.write(tmp.toPath(), now);
        Files.move(tmp.toPath(), new File(kept(), name + ".sav").toPath(), java.nio.file.StandardCopyOption.REPLACE_EXISTING);
        have = keptSaves();
        for (int i = KEEP; i < have.size(); i++) Files.deleteIfExists(have.get(i).toPath());
    }

    /** Puts a file in the save's place in one step; the current save is kept first. */
    void replaceSave(InputStream in) throws IOException {
        File tmp = new File(dir, "import.tmp");
        try (OutputStream out = new FileOutputStream(tmp)) { copy(in, out); }
        keepSave();
        Files.deleteIfExists(state("auto").toPath());       // it holds the save from before
        Files.move(tmp.toPath(), save().toPath(), java.nio.file.StandardCopyOption.REPLACE_EXISTING);
    }

    static File root(Context c) { return Place.now(c); }

    static List<Game> all(Context c) {
        List<Game> out = new ArrayList<>();
        for (File d : Place.games(root(c))) {
            Game g = new Game(d);
            if (g.rom().isFile() && g.readBanner()) { g.readMine(); out.add(g); }
        }
        out.sort((a, b) -> a.shown().compareToIgnoreCase(b.shown()));
        return out;
    }

    /** The name of a game's folder, from the first 0x160 bytes of its ROM; null when that isn't one. Versions and hacks of one game live side by side. */
    static String id(byte[] h) {
        if (h.length < 0x160 || crc(h, 0x15E) != (h[0x15E] & 0xFF | (h[0x15F] & 0xFF) << 8)) return null;
        StringBuilder id = new StringBuilder();
        for (int i = 12; i < 16; i++) id.append(Character.isLetterOrDigit((char) h[i]) && h[i] > 0 ? (char) h[i] : '_');
        return id.append(String.format("-%02x%02x", h[0x15E], h[0x15F])).toString();
    }
    /** The game this ROM is, when it is here already. */
    static Game find(Context c, InputStream in) throws IOException {
        byte[] h = new byte[0x160];
        int n = 0;
        for (int k; n < h.length && (k = in.read(h, n, h.length - n)) > 0; ) n += k;
        String id = n == h.length ? id(h) : null;
        Game g = id == null ? null : new Game(new File(root(c), id));
        if (g == null || !g.rom().isFile() || !g.readBanner()) return null;
        g.readMine();
        return g;
    }

    /** Copies a ROM (or the first .nds in a .zip) in. A game already here keeps its save. */
    static Game add(Context c, InputStream in, String name) throws IOException {
        File root = root(c), tmp = new File(root, "adding.tmp");
        if (!root.isDirectory() && !root.mkdirs()) throw new IOException("no storage for games");
        try {
            InputStream src = in;
            if (name != null && name.toLowerCase(java.util.Locale.ROOT).endsWith(".zip")) {
                ZipInputStream z = new ZipInputStream(in);
                ZipEntry e;
                do e = z.getNextEntry(); while (e != null && !e.getName().toLowerCase(java.util.Locale.ROOT).endsWith(".nds"));
                if (e == null) throw new IOException("there is no .nds file in this .zip");
                src = z;
            }
            try (OutputStream o = new FileOutputStream(tmp)) { copy(src, o); }
            byte[] h = new byte[0x160];
            try (RandomAccessFile f = new RandomAccessFile(tmp, "r")) {
                if (f.length() < 0x200) throw new IOException("this is not a DS ROM");
                f.readFully(h);
            }
            String id = id(h);
            if (id == null) throw new IOException("this is not a DS ROM, or it is damaged");
            Game g = new Game(new File(root, id));
            if (!g.dir.isDirectory() && !g.dir.mkdirs()) throw new IOException("no storage for the game");
            Files.move(tmp.toPath(), g.rom().toPath(), java.nio.file.StandardCopyOption.REPLACE_EXISTING);
            return g;
        } finally {
            Files.deleteIfExists(tmp.toPath());
        }
    }

    static void copy(InputStream in, OutputStream out) throws IOException {
        byte[] b = new byte[1 << 16];
        for (int n; (n = in.read(b)) > 0; ) out.write(b, 0, n);
    }

    private static int crc(byte[] d, int n) {
        int c = 0xFFFF;
        for (int i = 0; i < n; i++) { c ^= d[i] & 0xFF; for (int k = 0; k < 8; k++) c = (c & 1) != 0 ? c >> 1 ^ 0xA001 : c >> 1; }
        return c;
    }

    /** The title and icon the DS menu shows. */
    boolean readBanner() {
        try (RandomAccessFile f = new RandomAccessFile(rom(), "r")) {
            byte[] h = new byte[0x200];
            f.readFully(h);
            code = new String(h, 12, 4, StandardCharsets.US_ASCII);
            title = new String(h, 0, 12, StandardCharsets.US_ASCII).replace('\0', ' ').trim();
            long at = (h[0x68] & 0xFFL) | (h[0x69] & 0xFFL) << 8 | (h[0x6A] & 0xFFL) << 16 | (h[0x6B] & 0xFFL) << 24;
            if (at == 0 || at + 0x440 > f.length()) return true;
            byte[] b = new byte[0x440];
            f.seek(at);
            f.readFully(b);
            String t = new String(b, 0x340, 0x100, StandardCharsets.UTF_16LE);
            int end = t.indexOf('\0');
            String[] lines = (end >= 0 ? t.substring(0, end) : t).split("\n");
            // two or three lines: the title, perhaps a subtitle, and the publisher last
            if (lines.length > 0 && !lines[0].trim().isEmpty()) title = lines.length > 2 ? lines[0].trim() + (lines[0].trim().endsWith(":") ? " " : ": ") + lines[1].trim() : lines[0].trim();
            int[] pal = new int[16], px = new int[32 * 32];
            for (int i = 0; i < 16; i++) {
                int v = b[0x220 + 2 * i] & 0xFF | (b[0x221 + 2 * i] & 0xFF) << 8;
                pal[i] = i == 0 ? 0 : 0xFF000000 | (v & 31) * 255 / 31 << 16 | (v >> 5 & 31) * 255 / 31 << 8 | (v >> 10 & 31) * 255 / 31;
            }
            for (int i = 0; i < 1024; i++) {        // 4 bits a pixel, in 8x8 tiles
                int v = b[0x20 + i / 2] >> (i % 2 * 4) & 15, tile = i / 64;
                px[(tile / 4 * 8 + i % 64 / 8) * 32 + tile % 4 * 8 + i % 8] = pal[v];
            }
            icon = Bitmap.createBitmap(px, 32, 32, Bitmap.Config.ARGB_8888);
            return true;
        } catch (IOException | RuntimeException e) {
            return !title.isEmpty();
        }
    }

    /** Moves what the last session missed into the learned list; true when there is something new to compile. */
    private boolean learn() throws IOException {
        if (!missed().isFile()) return false;
        Set<String> known = new LinkedHashSet<>();
        if (learned().isFile()) known.addAll(Files.readAllLines(learned().toPath()));
        int before = known.size();
        for (String l : Files.readAllLines(missed().toPath())) if (l.matches("[79] [0-9a-f]{8} [at]")) known.add(l);
        if (known.size() > before) Files.write(learned().toPath(), known);
        Files.deleteIfExists(missed().toPath());
        return known.size() > before;
    }

    /** Compiles the game if it isn't, or if playing it showed more code. The message to show, "!" first when it failed. */
    String build(Context c, boolean force) {
        if (pack().isFile() && !Place.ownCode(c, this)) force = true;
        try {
            boolean more = learn();
            if (!force && !more && pack().isFile()) return "";
        } catch (IOException e) {
            if (!force && pack().isFile()) return "";
        }
        String m = Native.build(rom().getPath(), pack().getPath(), learned().getPath());
        if (!m.startsWith("!")) Place.compiled(c, this);
        return m;
    }

    String readSaveType() {
        try { return saveType().isFile() ? new String(Files.readAllBytes(saveType().toPath()), StandardCharsets.US_ASCII).trim() : ""; }
        catch (IOException e) { return ""; }
    }

    void delete() { delete(dir); }
    static void delete(File f) { File[] fs = f.listFiles(); if (fs != null) for (File x : fs) delete(x); f.delete(); }

    static InputStream open(File f) throws IOException { return new FileInputStream(f); }
}
