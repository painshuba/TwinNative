package dev.twinnative;

import android.text.InputType;
import android.view.View;
import android.view.ViewGroup;
import android.widget.EditText;
import android.widget.FrameLayout;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;
import java.util.List;

/** One game's cheat codes: switch, add, change, remove. */
final class CheatsView extends ScrollView {
    private final Look look;
    private final Game game;
    private final Runnable changed;
    private final LinearLayout page;
    private final List<Game.Cheat> all;

    CheatsView(Look look, Game game, Runnable changed) {
        super(look.c);
        this.look = look; this.game = game; this.changed = changed;
        all = game.cheats();
        page = look.column();
        page.setPadding(look.dp(20), look.dp(16), look.dp(20), look.dp(24));
        addView(page, new FrameLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT));
        setFocusable(false);
        fill(-1);
    }

    private void fill(int focus) {
        page.removeAllViews();
        LinearLayout top = look.row();
        top.addView(look.oneLine(look.text("Cheats", 22, look.text, true)), Look.share());
        top.addView(look.pill("Add a code", false, () -> edit(null)), look.after(12));
        page.addView(top);
        if (all.isEmpty()) page.addView(look.text("Action Replay codes, made for exactly this version of the game. A code that rewrites the game's program instead of its data may do nothing, because the program is compiled beforehand.", 14, look.quiet, false), look.below(16));
        for (Game.Cheat c : all) {
            LinearLayout r = look.row();
            r.setMinimumHeight(look.dp(52));
            r.setPadding(look.dp(16), look.dp(8), look.dp(16), look.dp(8));
            r.setBackground(look.shape(look.card, 12));
            look.ring(r, 12);
            r.addView(look.text(c.name, 15, look.text, true), Look.share());
            TextView on = look.text(c.on ? "On" : "Off", 14, c.on ? look.accent : look.quiet, true);
            r.addView(on, look.after(16));
            r.setOnClickListener(v -> { c.on = !c.on; store(page.indexOfChild(v)); });
            r.setOnLongClickListener(v -> { edit(c); return true; });
            page.addView(r, look.below(8));
            if (page.getChildCount() - 1 == focus) Look.focus(r);
        }
        if (!all.isEmpty()) page.addView(look.text("Hold one to change or remove it.", 13, look.quiet, false), look.below(12));
    }
    private void store(int focus) { game.writeCheats(all); fill(focus); changed.run(); }

    private void edit(Game.Cheat c) {
        LinearLayout box = look.column();
        box.setPadding(look.dp(20), look.dp(8), look.dp(20), 0);
        EditText name = new EditText(look.c), code = new EditText(look.c);
        name.setHint("Name"); name.setSingleLine(true);
        code.setHint("02000000 00000000"); code.setTypeface(android.graphics.Typeface.MONOSPACE);
        code.setInputType(InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_FLAG_MULTI_LINE | InputType.TYPE_TEXT_FLAG_NO_SUGGESTIONS);
        code.setMinLines(3);
        if (c != null) { name.setText(c.name); code.setText(c.code.trim()); }
        box.addView(name); box.addView(code);
        android.app.AlertDialog.Builder b = look.dialog().setTitle(c == null ? "Add a code" : "Change the code").setView(box).setPositiveButton("OK", null).setNegativeButton("Cancel", null);
        if (c != null) b.setNeutralButton("Remove", (d, w) -> { all.remove(c); store(-1); });
        android.app.AlertDialog d = b.show();
        d.getButton(android.content.DialogInterface.BUTTON_POSITIVE).setOnClickListener(v -> {      // stays open while the code is wrong
            String clean = Game.cleanCode(code.getText().toString());
            if (clean == null) { code.setError("Each line is two groups of eight digits, 0-9 and A-F."); return; }
            String n = name.getText().toString().trim();
            if (n.isEmpty()) n = "Code " + (all.size() + 1);
            if (c == null) all.add(new Game.Cheat(n, true, clean)); else { c.name = n; c.code = clean; }
            d.dismiss();
            store(-1);
        });
    }
}
