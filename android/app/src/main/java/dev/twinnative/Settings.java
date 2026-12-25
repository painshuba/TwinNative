package dev.twinnative;

import android.content.Context;
import android.view.KeyEvent;
import java.io.File;
import java.io.FileInputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.nio.file.Files;
import java.nio.file.StandardCopyOption;
import java.util.ArrayList;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;
import java.util.Properties;

/**
 * Every setting there is, and a file with the values that differ. A game can have a file of its own, whose values go first.
 * Files, not SharedPreferences: the library and a running game are two processes and both change them.
 */
final class Settings {
    static final int SWITCH = 0, LIST = 1, TEXT = 2, KEY = 3, ACTION = 4;

    static final class Item {
        final String key, title, note, normal;
        final int kind;
        final boolean perGame;
        String[] names, values;
        int max;                // TEXT: characters
        Item(String key, int kind, String title, String note, String normal, boolean perGame) { this.key = key; this.kind = kind; this.title = title; this.note = note; this.normal = normal; this.perGame = perGame; }
    }

    static final Map<String, List<Item>> SECTIONS = new LinkedHashMap<>();
    private static final Map<String, Item> ALL = new LinkedHashMap<>();
    private static List<Item> to;

    private static void section(String name) { SECTIONS.put(name, to = new ArrayList<>()); }
    private static Item add(Item i) { to.add(i); ALL.put(i.key, i); return i; }
    private static void onOff(String key, boolean normal, boolean perGame, String title, String note) { add(new Item(key, SWITCH, title, note, normal ? "1" : "0", perGame)); }
    /** choices: value, name, value, name… */
    private static void list(String key, String normal, boolean perGame, String title, String note, String... choices) {
        Item i = add(new Item(key, LIST, title, note, normal, perGame));
        i.names = new String[choices.length / 2]; i.values = new String[choices.length / 2];
        for (int k = 0; k < i.names.length; k++) { i.values[k] = choices[2 * k]; i.names[k] = choices[2 * k + 1]; }
    }
    private static void text(String key, String normal, int max, String title, String note) { add(new Item(key, TEXT, title, note, normal, false)).max = max; }
    private static void key(String key, int normal, String title) { add(new Item("key." + key, KEY, title, "", String.valueOf(normal), true)); }
    private static void action(String key, String title, String note) { add(new Item(key, ACTION, title, note, "", false)); }

    static {
        section("General");
        list("theme", "system", false, "Theme", "", "system", "As the device", "dark", "Dark", "light", "Light");
        list("cover", "box", false, "Game cards show", "Box art is downloaded from GameTDB, by the game's code.", "box", "Box art", "screen", "The last thing on screen", "icon", "The game's icon");
        list("fast", "400", true, "Fast-forward speed", "The most it goes. Stays at the speed the device can hold evenly.", "200", "2x", "300", "3x", "400", "4x", "600", "6x", "0", "No limit");
        onOff("fastToggle", false, true, "Fast forward stays on", "Press once to start and once to stop, instead of holding the button.");
        list("rewind", "0", true, "Rewind", "Hold its button to go back. Uses up to 160 MB of memory.", "0", "Off", "30", "Last 30 seconds", "60", "Last minute", "120", "Last 2 minutes");
        onOff("autoSave", false, true, "Save state on leaving", "Kept apart from your own save states.");
        onOff("autoLoad", false, true, "Continue where you left", "Starts from the state above. The game's own save goes back with it.");
        list("stats", "0", false, "Show speed", "", "0", "Off", "1", "Frames a second", "2", "Everything");

        section("Graphics");
        list("renderer", "gpu", true, "3D is drawn by", "The graphics chip manages high resolutions with less power. Both should look the same.", "gpu", "Graphics chip (GPU)", "cpu", "Processor (CPU)");
        list("scale", "1", true, "3D resolution", "From 2x on. Higher is sharper and takes more power.", "1", "1x, as on the DS", "2", "2x", "3", "3x", "4", "4x", "5", "5x", "6", "6x", "7", "7x", "8", "8x");
        onOff("adapt", true, true, "Lower it when needed", "A smaller 3D resolution for scenes that would not run smoothly, and back up after them.");
        list("smooth", "0", true, "Frame rate", "Draws frames between the game's own. The game keeps its speed.", "0", "The game's own", "60", "Up to 60 fps", "120", "Up to 120 fps");
        list("textures", "0", true, "Textures", "The pictures on 3D shapes. From 2x on, drawn by the graphics chip.", "0", "Original pixels", "1", "Smooth", "2", "Smooth, with crisp outlines");
        list("effect", "0", true, "Screen shader", "Over 2D and 3D alike, by the graphics chip. Takes the place of the filter below.", "0", "None", "1", "LCD panel", "2", "CRT television", "3", "Glow", "4", "Vivid", "5", "Sharpen", "6", "Old handheld", "7", "Your own shader");
        list("strength", "100", true, "Shader strength", "", "25", "25%", "50", "50%", "75", "75%", "100", "100%");
        list("effectOn", "0", true, "Shader on", "", "0", "Both screens", "1", "The top screen", "2", "The bottom screen");
        list("filter", "sharp", true, "Filter", "", "sharp", "Sharp pixels", "smooth", "Smooth", "grid", "LCD grid", "lines", "Scanlines");
        onOff("soften", false, true, "Soften 2D graphics", "Rounds off the stairs in sprites and text.");
        onOff("colours", false, true, "DS colours", "Paler, like the console's own panels.");
        onOff("direct", true, false, "Quick pictures", "Shows each picture as soon as it is ready. Turn it off if a screen stays black or flickers.");
        list("swapped", "0", true, "Upper display shows", "", "0", "The top screen", "1", "The bottom screen");
        list("size", "fit", true, "Size", "", "fit", "As large as fits, 4:3", "whole", "Whole pixels only", "fill", "Fill the display (stretched)");
        list("alignUpper", "middle", true, "Position on the upper display", "", "top", "Top", "middle", "Middle", "bottom", "Bottom");
        list("alignLower", "middle", true, "Position on the lower display", "", "top", "Top", "middle", "Middle", "bottom", "Bottom");
        list("single", "side", true, "With one display", "How both screens share it.", "side", "Side by side", "large", "One large, one small", "stack", "One above the other", "one", "Only one, swap to see the other");
        list("gap", "0", true, "Gap between the screens", "With one display.", "0", "None", "8", "Small", "24", "Medium", "64", "Like the DS's hinge");

        section("Sound");
        onOff("sound", true, true, "Sound", "");
        list("volume", "100", true, "Volume", "", "10", "10%", "20", "20%", "30", "30%", "40", "40%", "50", "50%", "60", "60%", "70", "70%", "80", "80%", "90", "90%", "100", "100%");
        list("delay", "50", true, "Delay", "Raise it if the sound crackles.", "30", "Short", "50", "Medium", "90", "Long", "140", "Very long");
        onOff("fastMute", false, true, "Silent fast forward", "");

        section("Controls");
        onOff("swapButtons", false, true, "Swap A/B and X/Y", "");
        onOff("stick", true, true, "Left stick works as the D-pad", "");
        onOff("buzz", false, false, "Vibrate on touch", "");
        key("a", KeyEvent.KEYCODE_BUTTON_A, "A"); key("b", KeyEvent.KEYCODE_BUTTON_B, "B"); key("x", KeyEvent.KEYCODE_BUTTON_X, "X"); key("y", KeyEvent.KEYCODE_BUTTON_Y, "Y");
        key("l", KeyEvent.KEYCODE_BUTTON_L1, "L"); key("r", KeyEvent.KEYCODE_BUTTON_R1, "R"); key("start", KeyEvent.KEYCODE_BUTTON_START, "Start"); key("select", KeyEvent.KEYCODE_BUTTON_SELECT, "Select");
        key("up", KeyEvent.KEYCODE_DPAD_UP, "Up"); key("down", KeyEvent.KEYCODE_DPAD_DOWN, "Down"); key("left", KeyEvent.KEYCODE_DPAD_LEFT, "Left"); key("right", KeyEvent.KEYCODE_DPAD_RIGHT, "Right");
        key("fast", KeyEvent.KEYCODE_BUTTON_R2, "Fast forward"); key("rewind", KeyEvent.KEYCODE_BUTTON_L2, "Rewind"); key("swap", KeyEvent.KEYCODE_BUTTON_THUMBR, "Swap screens"); key("blow", KeyEvent.KEYCODE_BUTTON_THUMBL, "Blow into the microphone");
        key("quickSave", 0, "Quick save state"); key("quickLoad", 0, "Quick load state"); key("lid", 0, "Close or open the lid"); key("shot", 0, "Screenshot"); key("menu", KeyEvent.KEYCODE_BUTTON_MODE, "Menu (Back always works)");

        section("Console");
        text("name", "Twin", 10, "Your name", "Games read this section when they start.");
        text("message", "", 26, "Message", "");
        list("language", "1", true, "Language", "For games that hold several.", "0", "Japanese", "1", "English", "2", "French", "3", "German", "4", "Italian", "5", "Spanish");
        list("colour", "11", false, "Favourite colour", "", "0", "Grey", "1", "Brown", "2", "Red", "3", "Pink", "4", "Orange", "5", "Yellow", "6", "Lime", "7", "Green", "8", "Dark green", "9", "Sea green", "10", "Turquoise", "11", "Blue", "12", "Dark blue", "13", "Purple", "14", "Violet", "15", "Magenta");
        list("month", "1", false, "Birthday: month", "", months());
        list("day", "1", false, "Birthday: day", "", days());
        list("clock", "0", true, "Game clock", "For events at another time of day.", "0", "The device's time", "-43200", "12 hours behind", "-21600", "6 hours behind", "-10800", "3 hours behind", "10800", "3 hours ahead", "21600", "6 hours ahead", "43200", "12 hours ahead");
        onOff("clockSync", true, true, "Keep the clock right", "Sets it again after sleep, a save state or rewinding.");

        section("Data");
        action("place", "Where games are kept", "");
        action("folder", "Add a folder of games", "Copies every .nds and .zip in it that isn't here yet.");
        action("shader", "Choose your own shader", "A text file with a GLSL shader, for Graphics > Screen shader.");
        action("backup", "Back up", "Saves, save states, cheats and settings in one .zip. No games.");
        action("restore", "Restore a backup", "The saves here now are kept under Earlier saves.");
        action("reset", "Reset all settings", "Not the settings of single games.");
        action("about", "About TwinNative", "");
    }
    private static String[] months() { String[] m = {"January", "February", "March", "April", "May", "June", "July", "August", "September", "October", "November", "December"}, o = new String[24]; for (int i = 0; i < 12; i++) { o[2 * i] = "" + (i + 1); o[2 * i + 1] = m[i]; } return o; }
    private static String[] days() { String[] o = new String[62]; for (int i = 0; i < 31; i++) o[2 * i] = o[2 * i + 1] = "" + (i + 1); return o; }

    static final int OWN_EFFECT = 7;
    static File ownEffectFile(Context c) { return new File(c.getFilesDir(), "shader.glsl"); }
    static String ownEffect(Context c) {
        try { return ownEffectFile(c).isFile() ? new String(Files.readAllBytes(ownEffectFile(c).toPath()), java.nio.charset.StandardCharsets.UTF_8) : null; } catch (IOException e) { return null; }
    }

    static Item item(String key) { return ALL.get(key); }

    // ---- values ----

    final File file;
    final Settings under;           // where to look for what is not set here
    private final Properties own = new Properties();

    Settings(File file, Settings under) { this.file = file; this.under = under; load(); }
    static Settings app(Context c) { return new Settings(new File(c.getFilesDir(), "settings.txt"), null); }
    static Settings of(Context c, Game g) { return new Settings(g.settings(), app(c)); }

    void load() {
        own.clear();
        if (file.isFile()) try (InputStream in = new FileInputStream(file)) { own.load(in); } catch (IOException | IllegalArgumentException ignored) { own.clear(); }
        if (under != null) under.load();
    }

    boolean has(String key) { return own.getProperty(key) != null; }

    String get(String key) {
        String v = own.getProperty(key);
        Item i = ALL.get(key);
        if (v != null && i.kind == LIST && !java.util.Arrays.asList(i.values).contains(v)) v = null;
        return v != null ? v : under != null ? under.get(key) : i.normal;
    }
    int number(String key) { try { return Integer.parseInt(get(key)); } catch (NumberFormatException e) { return 0; } }
    boolean on(String key) { return "1".equals(get(key)); }

    /** Back to normal, except for where the games are. */
    void reset() { String place = get("place"); own.clear(); set("place", place.isEmpty() ? null : place); }

    /** null: back to what applies otherwise. */
    void set(String key, String value) {
        if (value == null) own.remove(key); else own.setProperty(key, value);
        File tmp = new File(file.getPath() + ".tmp");
        try {
            try (OutputStream out = Files.newOutputStream(tmp.toPath())) { own.store(out, null); }
            Files.move(tmp.toPath(), file.toPath(), StandardCopyOption.REPLACE_EXISTING);
        } catch (IOException e) { android.util.Log.w("TwinNative", "a setting was not stored", e); }
    }

    /** As the settings pages show it. */
    String shown(Item i) {
        String v = get(i.key);
        if (i.kind == LIST) return i.names[java.util.Arrays.asList(i.values).indexOf(v)];
        if (i.kind == KEY) return keyName(v);
        return i.kind == TEXT ? v.isEmpty() ? "None" : v : "";
    }
    private static String keyName(String v) {
        int k;
        try { k = Integer.parseInt(v); } catch (NumberFormatException e) { k = 0; }
        if (k == 0) return "Not set";
        String s = KeyEvent.keyCodeToString(k).replace("KEYCODE_", "").replace("BUTTON_", "").replace("DPAD_", "D-pad ").replace('_', ' ');
        switch (s) { case "THUMBL": return "L3"; case "THUMBR": return "R3"; case "MODE": return "Home"; case "L1": case "R1": case "L2": case "R2": return s;
            default: return s.startsWith("D-pad") ? "D-pad " + s.substring(6).toLowerCase(java.util.Locale.ROOT) : s.length() < 2 ? s : s.charAt(0) + s.substring(1).toLowerCase(java.util.Locale.ROOT); }
    }
}
