package dev.twinnative;

import android.app.AlertDialog;
import android.text.InputFilter;
import android.text.InputType;
import android.view.Gravity;
import android.view.KeyEvent;
import android.view.View;
import android.view.ViewGroup;
import android.widget.EditText;
import android.widget.FrameLayout;
import android.widget.HorizontalScrollView;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;
import java.util.List;
import java.util.Map;
import java.util.function.Consumer;

/** The settings pages: for all games, for one game, or both to choose from while one runs. */
final class SettingsView extends LinearLayout {
    private final Look look;
    private final Settings all, game;
    private final Runnable changed;
    private final Consumer<String> action;
    private final LinearLayout tabs, page;
    private final ScrollView scroll;
    View here;                          // the chosen section's tab
    private String section;
    private boolean mine;               // changing the game's own values
    private final boolean both;

    /** game: null for the app's settings alone. both: the page can switch between the two. action: for the Data section; null leaves it out. */
    SettingsView(Look look, String title, Settings all, Settings game, boolean both, Runnable changed, Consumer<String> action) {
        super(look.c);
        this.look = look; this.all = all; this.game = game; this.both = both; this.changed = changed; this.action = action;
        mine = game != null && !both;
        section = mine ? "Graphics" : "General";
        boolean broad = getResources().getConfiguration().screenWidthDp >= 560;
        setOrientation(broad ? HORIZONTAL : VERTICAL);
        tabs = new LinearLayout(look.c);
        tabs.setOrientation(broad ? VERTICAL : HORIZONTAL);
        LinearLayout side = look.column();
        side.setPadding(look.dp(20), look.dp(16), look.dp(broad ? 8 : 20), look.dp(broad ? 16 : 4));
        side.addView(look.oneLine(look.text(title, 22, look.text, true)));
        FrameLayout.LayoutParams fill = new FrameLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
        ViewGroup box = Look.still(broad ? new ScrollView(look.c) : new HorizontalScrollView(look.c));
        box.setVerticalScrollBarEnabled(false); box.setHorizontalScrollBarEnabled(false);
        box.addView(tabs, fill);
        side.addView(box, look.below(12));
        addView(side, broad ? new LayoutParams(look.dp(180), ViewGroup.LayoutParams.MATCH_PARENT) : Look.wide());
        page = look.column();
        page.setPadding(look.dp(broad ? 8 : 20), look.dp(broad ? 16 : 8), look.dp(20), look.dp(24));
        scroll = Look.still(new ScrollView(look.c));
        scroll.addView(page, fill);
        addView(scroll, broad ? new LayoutParams(0, ViewGroup.LayoutParams.MATCH_PARENT, 1) : new LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, 0, 1));
        fillTabs();
        fillPage(-1);
    }

    private Settings values() { return mine ? game : all; }

    private boolean shows(Settings.Item i) { return i.kind == Settings.ACTION ? action != null : !mine || i.perGame; }

    void go(String to) { section = to; fillTabs(); fillPage(-1); scroll.scrollTo(0, 0); }

    private void fillTabs() {
        boolean broad = tabs.getOrientation() == VERTICAL;
        tabs.removeAllViews();
        for (Map.Entry<String, List<Settings.Item>> e : Settings.SECTIONS.entrySet()) {
            if (e.getValue().stream().noneMatch(this::shows)) continue;
            String name = e.getKey();
            boolean here = name.equals(section);
            TextView t = look.text(name, 15, here ? look.onAccent : look.text, true);
            t.setGravity(Gravity.CENTER_VERTICAL);
            t.setMinimumHeight(look.dp(40));
            t.setPadding(look.dp(14), 0, look.dp(14), 0);
            t.setBackground(look.shape(here ? look.accent : 0, 12));
            look.ring(t, 12);
            t.setOnClickListener(v -> { int at = tabs.indexOfChild(v); go(name); Look.focus(tabs.getChildAt(at)); });
            LinearLayout.LayoutParams p = broad ? Look.wide() : look.after(0);
            if (broad) p.bottomMargin = look.dp(4); else p.rightMargin = look.dp(6);
            tabs.addView(t, p);
            if (here) this.here = t;
        }
    }

    private void fillPage(int focus) {
        page.removeAllViews();
        if (both) {
            LinearLayout r = look.row();
            r.addView(look.pill("All games", !mine, () -> { mine = false; go(section); whose(0); }));
            r.addView(look.pill("Only this game", mine, () -> { mine = true; if (Settings.SECTIONS.get(section).stream().noneMatch(this::shows)) section = "Graphics"; go(section); whose(1); }), look.after(8));
            LinearLayout.LayoutParams p = Look.wide(); p.bottomMargin = look.dp(12);
            page.addView(r, p);
        }
        boolean keys = false;
        for (Settings.Item i : Settings.SECTIONS.get(section)) {
            if (!shows(i)) continue;
            if (i.kind == Settings.KEY && !keys) { keys = true; heading("Buttons"); }
            if (i.key.equals("key.fast")) heading("Shortcuts");
            View v = row(i);
            LinearLayout.LayoutParams p = Look.wide(); p.bottomMargin = look.dp(6);
            page.addView(v, p);
            if (page.getChildCount() - 1 == focus) Look.focus(v);
        }
    }
    private void whose(int at) { Look.focus(((ViewGroup) page.getChildAt(0)).getChildAt(at)); }
    private void heading(String s) { TextView t = look.text(s, 13, look.quiet, true); t.setPadding(look.dp(4), look.dp(12), 0, look.dp(8)); page.addView(t); }

    private View row(Settings.Item i) {
        Settings s = values();
        LinearLayout r = look.row();
        r.setMinimumHeight(look.dp(52));
        r.setPadding(look.dp(16), look.dp(8), look.dp(16), look.dp(8));
        r.setBackground(look.shape(look.card, 12));
        look.ring(r, 12);
        LinearLayout words = look.column();
        words.addView(look.text(i.title, 15, look.text, true));
        boolean own = mine && s.has(i.key);
        String note = own ? "Set for this game. Hold to undo." : i.key.equals("place") ? s.get("place").isEmpty() ? "Inside the app. Compiled code, saves, states and the games' copies." : s.get("place") : i.note;
        if (!note.isEmpty()) words.addView(look.text(note, 13, own ? look.accent : look.quiet, false));
        r.addView(words, Look.share());
        if (i.kind == Settings.SWITCH) r.addView(toggle(s.on(i.key)), sized(46, 26));
        else if (i.kind != Settings.ACTION) {
            TextView v = look.oneLine(look.text(s.shown(i), 14, look.accent, true));
            v.setGravity(Gravity.END);
            r.addView(v, look.after(16));
        }
        r.setContentDescription(i.title + ", " + (i.kind == Settings.SWITCH ? s.on(i.key) ? "on" : "off" : s.shown(i)));
        r.setOnClickListener(v -> tapped(i, page.indexOfChild(v)));
        if (i.kind != Settings.ACTION) r.setOnLongClickListener(v -> { if (!s.has(i.key)) return false; store(i, null, page.indexOfChild(v)); return true; });
        return r;
    }

    private LinearLayout.LayoutParams sized(int w, int h) { LinearLayout.LayoutParams p = new LinearLayout.LayoutParams(look.dp(w), look.dp(h)); p.leftMargin = look.dp(16); return p; }

    private View toggle(boolean on) {
        FrameLayout f = new FrameLayout(look.c);
        f.setBackground(look.shape(on ? look.accent : look.raised, 13));
        View knob = new View(look.c);
        knob.setBackground(look.shape(on ? look.onAccent : look.quiet, 9));
        FrameLayout.LayoutParams p = new FrameLayout.LayoutParams(look.dp(18), look.dp(18), Gravity.CENTER_VERTICAL | (on ? Gravity.END : Gravity.START));
        p.leftMargin = p.rightMargin = look.dp(4);
        f.addView(knob, p);
        return f;
    }

    private void store(Settings.Item i, String value, int at) { values().set(i.key, value); fillPage(at); changed.run(); }

    private void tapped(Settings.Item i, int at) {
        Settings s = values();
        switch (i.kind) {
            case Settings.SWITCH: store(i, s.on(i.key) ? "0" : "1", at); break;
            case Settings.LIST:
                look.dialog().setTitle(i.title).setSingleChoiceItems(i.names, java.util.Arrays.asList(i.values).indexOf(s.get(i.key)), (d, n) -> { d.dismiss(); store(i, i.values[n], at); }).show();
                break;
            case Settings.TEXT: {
                EditText e = new EditText(look.c);
                e.setText(s.get(i.key));
                e.setSingleLine(true);
                e.setInputType(InputType.TYPE_CLASS_TEXT);
                e.setFilters(new InputFilter[]{new InputFilter.LengthFilter(i.max)});
                look.dialog().setTitle(i.title).setView(look.field(e)).setPositiveButton("OK", (d, w) -> store(i, e.getText().toString().trim(), at)).setNegativeButton("Cancel", null).show();
                break; }
            case Settings.KEY: listen(i, at); break;
            default: action.accept(i.key);
        }
    }

    /** Waits for the button to use. Back stays free: it always opens the menu. */
    private void listen(Settings.Item i, int at) {
        boolean[] armed = new boolean[1];       // the press that opened this must end first
        AlertDialog d = look.dialog().setTitle(i.title).setMessage("Press the button to use for this.").setNeutralButton("Remove", (x, w) -> store(i, "0", at)).setNegativeButton("Cancel", null).create();
        d.setOnKeyListener((x, code, e) -> {
            if (code == KeyEvent.KEYCODE_BACK || code == KeyEvent.KEYCODE_VOLUME_UP || code == KeyEvent.KEYCODE_VOLUME_DOWN) return false;
            if (e.getAction() == KeyEvent.ACTION_DOWN) { if (e.getRepeatCount() == 0) armed[0] = true; return true; }
            if (!armed[0]) return true;
            d.dismiss();
            take(code);
            store(i, String.valueOf(code), at);
            return true;
        });
        d.show();
    }
    /** A button does one thing: whatever else used it loses it. */
    private void take(int code) {
        Settings s = values();
        for (Settings.Item k : Settings.SECTIONS.get("Controls")) if (k.kind == Settings.KEY && s.number(k.key) == code) s.set(k.key, "0");
    }
}
