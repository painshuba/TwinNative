package dev.twinnative;

import android.app.AlertDialog;
import android.content.Context;
import android.content.res.Configuration;
import android.graphics.Typeface;
import android.graphics.drawable.GradientDrawable;
import android.graphics.drawable.StateListDrawable;
import android.text.TextUtils;
import android.view.Gravity;
import android.view.KeyEvent;
import android.view.View;
import android.view.ViewGroup;
import android.widget.LinearLayout;
import android.widget.TextView;

/** The colours and the few shapes all pages are made of: cards, pills, and an amber ring around what the buttons act on. */
final class Look {
    final Context c;
    final boolean dark;
    final int back, card, raised, line, text, quiet, accent, onAccent, ring;
    private final float density;

    Look(Context c, String theme) {
        this.c = c;
        density = c.getResources().getDisplayMetrics().density;
        dark = theme.equals("dark") || (!theme.equals("light") && (c.getResources().getConfiguration().uiMode & Configuration.UI_MODE_NIGHT_MASK) != Configuration.UI_MODE_NIGHT_NO);
        back = dark ? 0xFF101715 : 0xFFF2F5F1; card = dark ? 0xFF1A2421 : 0xFFFFFFFF; raised = dark ? 0xFF26332F : 0xFFE2E9E4; line = dark ? 0x1FFFFFFF : 0x1F000000;
        text = dark ? 0xFFF0F5F2 : 0xFF15201C; quiet = dark ? 0xFFA6B7B0 : 0xFF55645E; accent = dark ? 0xFF5BC8AF : 0xFF0F7862; onAccent = dark ? 0xFF08211B : 0xFFFFFFFF; ring = dark ? 0xFFF2B84B : 0xFFC47F0A;
    }

    int dp(float v) { return Math.round(v * density); }

    GradientDrawable shape(int colour, float radius) { GradientDrawable d = new GradientDrawable(); d.setColor(colour); d.setCornerRadius(dp(radius)); return d; }

    /** The ring is drawn over a view while it has the focus. What has it keeps it when the screen is touched, so that the next press of a button counts. */
    void ring(View v, float radius) {
        GradientDrawable d = new GradientDrawable();
        d.setColor(0);
        d.setCornerRadius(dp(radius));
        d.setStroke(dp(3), ring);
        StateListDrawable s = new StateListDrawable();
        s.addState(new int[]{android.R.attr.state_focused}, d);
        v.setForeground(s);
        v.setDefaultFocusHighlightEnabled(false);
        v.setFocusable(true);
        v.setClickable(true);
        v.setOnFocusChangeListener((x, on) -> x.setFocusableInTouchMode(on));       // only this one: others would take a first tap for themselves
    }

    /** Puts the ring on a view, also while Android takes the player for one who touches: it would keep the first press of a button for itself. */
    static boolean focus(View v) {
        if (v == null || !v.isFocusable()) return false;
        v.setFocusableInTouchMode(true);
        if (v.requestFocus()) return true;
        v.setFocusableInTouchMode(false);
        return false;
    }
    /** The ring on the first thing of a page. Asked itself, a page that is not laid out yet gives the focus to its scroll view. */
    static boolean first(View v) {
        if (v.getVisibility() != View.VISIBLE) return false;
        if (v instanceof SettingsView && focus(((SettingsView) v).here)) return true;
        if (!(v instanceof ViewGroup)) return focus(v);
        ViewGroup g = (ViewGroup) v;
        if (!scrolls(g) && g.isClickable() && focus(g)) return true;
        for (int i = 0; i < g.getChildCount(); i++) if (first(g.getChildAt(i))) return true;
        return false;
    }
    private static boolean scrolls(View v) { return v instanceof android.widget.ScrollView || v instanceof android.widget.HorizontalScrollView; }
    /** A scroll view that never takes the ring itself. */
    static <T extends View> T still(T scroll) { scroll.setFocusable(false); return scroll; }

    TextView text(String s, float size, int colour, boolean strong) {
        TextView t = new TextView(c);
        t.setText(s);
        t.setTextSize(size);
        t.setTextColor(colour);
        if (strong) t.setTypeface(Typeface.create("sans-serif-medium", Typeface.NORMAL));
        return t;
    }
    TextView oneLine(TextView t) { t.setMaxLines(1); t.setEllipsize(TextUtils.TruncateAt.END); return t; }

    TextView pill(String s, boolean chosen, Runnable tapped) {
        TextView t = text(s, 14, chosen ? onAccent : text, true);
        t.setMaxLines(1);
        t.setGravity(Gravity.CENTER);
        t.setPadding(dp(14), 0, dp(14), 0);
        t.setMinimumHeight(dp(36));
        t.setBackground(shape(chosen ? accent : raised, 18));
        ring(t, 18);
        t.setOnClickListener(v -> tapped.run());
        return t;
    }

    LinearLayout row() { LinearLayout r = new LinearLayout(c); r.setGravity(Gravity.CENTER_VERTICAL); return r; }
    LinearLayout column() { LinearLayout l = new LinearLayout(c); l.setOrientation(LinearLayout.VERTICAL); return l; }
    static LinearLayout.LayoutParams wide() { return new LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT); }
    static LinearLayout.LayoutParams share() { return new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1); }
    LinearLayout.LayoutParams after(float left) { LinearLayout.LayoutParams p = new LinearLayout.LayoutParams(ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT); p.leftMargin = dp(left); return p; }
    LinearLayout.LayoutParams below(float top) { LinearLayout.LayoutParams p = wide(); p.topMargin = dp(top); return p; }

    /** What the buttons do on this page: name, action, name, action… */
    LinearLayout hints(String... what) {
        LinearLayout r = row();
        r.setPadding(dp(20), dp(6), dp(20), dp(8));
        for (int i = 0; i < what.length; i += 2) {
            TextView b = text(what[i], 12, text, true);
            b.setGravity(Gravity.CENTER);
            b.setPadding(dp(7), dp(1), dp(7), dp(1));
            b.setBackground(shape(raised, 9));
            r.addView(b, after(i == 0 ? 0 : 16));
            r.addView(text(what[i + 1], 12, quiet, false), after(6));
        }
        return r;
    }

    /** A text field with the space a dialog's own text has around it. */
    View field(View v) { LinearLayout l = column(); l.setPadding(dp(20), dp(8), dp(20), 0); l.addView(v); return l; }

    AlertDialog.Builder dialog() { return new AlertDialog.Builder(c, dark ? R.style.DialogDark : R.style.DialogLight).setOnKeyListener((d, code, e) -> { int k = plain(code); return k != code && ((AlertDialog) d).dispatchKeyEvent(as(k, e)); }); }

    /** A presses and B goes back. Android does that by itself only where the device's own button table says so. */
    static int plain(int code) { return code == KeyEvent.KEYCODE_BUTTON_A ? KeyEvent.KEYCODE_DPAD_CENTER : code == KeyEvent.KEYCODE_BUTTON_B ? KeyEvent.KEYCODE_BACK : code; }
    static KeyEvent as(int code, KeyEvent e) { return new KeyEvent(e.getDownTime(), e.getEventTime(), e.getAction(), code, e.getRepeatCount()); }

    static String time(long seconds) { return seconds < 60 ? "under a minute" : seconds < 3600 ? seconds / 60 + " min" : seconds / 3600 + " h " + seconds % 3600 / 60 + " min"; }
    static String ago(long then) {
        long days = java.time.temporal.ChronoUnit.DAYS.between(java.time.Instant.ofEpochMilli(then).atZone(java.time.ZoneId.systemDefault()).toLocalDate(), java.time.LocalDate.now());
        return days <= 0 ? "today" : days == 1 ? "yesterday" : days < 60 ? days + " days ago" : days / 30 + " months ago";
    }
}
