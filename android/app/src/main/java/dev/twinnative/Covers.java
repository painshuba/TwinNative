package dev.twinnative;

import android.graphics.Bitmap;
import android.graphics.BitmapFactory;
import android.os.Handler;
import android.os.Looper;
import android.widget.ImageView;
import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.IOException;
import java.io.InputStream;
import java.net.HttpURLConnection;
import java.net.URL;
import java.nio.file.Files;
import java.nio.file.StandardCopyOption;
import java.util.ArrayList;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;
import java.util.Set;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;

/**
 * The pictures on the library's cards. Box art comes from GameTDB, whose players collect it, by the four letters each game carries in its
 * header; nothing else is sent. It is asked for once a game and kept in the game's folder.
 */
final class Covers {
    private Covers() {}
    private static final String SITE = "https://art.gametdb.com/ds/", US = "US", EN = "EN";
    private static final int MOST = 4 << 20;
    private static final long AGAIN = 14 * 86400000L;       // when to look again for one that wasn't there

    static File own(Game g) { return new File(g.dir, "cover.png"); }
    static File box(Game g) { return new File(g.dir, "box.jpg"); }
    private static File none(Game g) { return new File(g.dir, "box-none.txt"); }

    /** What a card shows for this game, or null: then it is the icon. how: the setting "cover". */
    static File of(Game g, String how) {
        if (own(g).isFile()) return own(g);
        File f = how.equals("box") ? box(g) : how.equals("screen") ? g.shot() : null;
        return f != null && f.isFile() ? f : null;
    }

    // ---- decoded pictures, read in the background ----

    private static final ExecutorService reader = Executors.newFixedThreadPool(2);
    private static final Map<String, Bitmap> kept = new LinkedHashMap<String, Bitmap>(64, .75f, true) {
        @Override protected boolean removeEldestEntry(Map.Entry<String, Bitmap> e) { return size() > 120; }
    };
    /** Puts the picture into the view: at once when it was used lately, else as soon as it is read. */
    static void show(File f, ImageView v) {
        String key = f.getPath() + f.lastModified();
        Bitmap b;
        synchronized (kept) { b = kept.get(key); }
        if (b != null) { v.setImageBitmap(b); return; }
        Handler ui = new Handler(Looper.getMainLooper());
        reader.execute(() -> {
            Bitmap r = read(f);
            if (r == null) return;
            synchronized (kept) { kept.put(key, r); }
            ui.post(() -> v.setImageBitmap(r));
        });
    }
    private static Bitmap read(File f) {
        BitmapFactory.Options o = new BitmapFactory.Options();
        o.inJustDecodeBounds = true;
        BitmapFactory.decodeFile(f.getPath(), o);
        if (o.outWidth <= 0) return null;
        boolean screens = o.outWidth == 256 && o.outHeight == 384;
        o.inJustDecodeBounds = false;
        o.inSampleSize = Math.max(1, Integer.highestOneBit(o.outWidth / 380 < 1 ? 1 : o.outWidth / 380));       // cards are not larger
        Bitmap b = BitmapFactory.decodeFile(f.getPath(), o);
        return b != null && screens ? Bitmap.createBitmap(b, 0, 0, 256, 192) : b;
    }

    // ---- box art ----

    /** GameTDB's folders to look in, the likely one first. The code's last letter says where a game was sold. */
    static List<String> regions(char c) {
        String first;
        switch (c) {
            case 'J': first = "JA"; break;
            case 'K': first = "KO"; break;
            case 'C': first = "ZH"; break;
            case 'D': first = "DE"; break;
            case 'F': first = "FR"; break;
            case 'I': first = "IT"; break;
            case 'S': first = "ES"; break;
            case 'H': first = "NL"; break;
            case 'R': first = "RU"; break;
            case 'E': case 'T': case 'O': first = US; break;       // O: one version for America and Europe
            default: first = EN;
        }
        Set<String> all = new java.util.LinkedHashSet<>(List.of(first, US, EN));
        if (first.equals("JA")) all = Set.of(first);
        return new ArrayList<>(all);
    }

    private static final ExecutorService loader = Executors.newSingleThreadExecutor();
    private static boolean busy;

    /** Fetches what is missing, one after the other; found runs on the main thread after each. */
    static void fetch(List<Game> games, String version, Runnable found) {
        if (busy) return;
        List<Game> want = new ArrayList<>();
        for (Game g : games) if (g.code.matches("[A-Z0-9]{4}") && !box(g).isFile() && System.currentTimeMillis() - none(g).lastModified() > AGAIN) want.add(g);
        if (want.isEmpty()) return;
        busy = true;
        Handler ui = new Handler(Looper.getMainLooper());
        loader.execute(() -> {
            try {
                for (Game g : want) {
                    byte[] b = null;
                    search:
                    for (String size : new String[]{"coverHQ", "coverM", "cover"}) for (String r : regions(g.code.charAt(3))) if ((b = get(SITE + size + "/" + r + "/" + g.code + ".jpg", version)) != null) break search;
                    if (b != null && BitmapFactory.decodeByteArray(b, 0, b.length) == null) b = null;
                    if (!g.dir.isDirectory()) continue;     // removed meanwhile
                    if (b == null) { Files.write(none(g).toPath(), new byte[0]); none(g).setLastModified(System.currentTimeMillis()); continue; }
                    File tmp = new File(g.dir, "box.tmp");
                    Files.write(tmp.toPath(), b);
                    Files.move(tmp.toPath(), box(g).toPath(), StandardCopyOption.REPLACE_EXISTING);
                    Files.deleteIfExists(none(g).toPath());
                    ui.post(found);
                }
            } catch (IOException | RuntimeException e) {     // no network, or the site is away: the next time the library opens
                android.util.Log.w("TwinNative", "box art: stopped", e);
            } finally {
                ui.post(() -> busy = false);
            }
        });
    }

    /** The file, or null when there is none at that address. Anything else that goes wrong ends the search. */
    static byte[] get(String address, String version) throws IOException {
        HttpURLConnection c = (HttpURLConnection) new URL(address).openConnection();
        try {
            c.setConnectTimeout(8000);
            c.setReadTimeout(15000);
            c.setRequestProperty("User-Agent", "TwinNative/" + version + " (+https://github.com/painshuba/TwinNative)");
            int code = c.getResponseCode();
            if (code == 404 || code == 410) return null;
            if (code != 200) throw new IOException("the site answered " + code);
            try (InputStream in = c.getInputStream()) {
                ByteArrayOutputStream out = new ByteArrayOutputStream();
                byte[] b = new byte[1 << 15];
                for (int n; (n = in.read(b)) > 0; ) { out.write(b, 0, n); if (out.size() > MOST) return null; }
                return out.toByteArray();
            }
        } finally { c.disconnect(); }
    }
}
