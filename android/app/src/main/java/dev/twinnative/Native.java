package dev.twinnative;

import android.view.Surface;

/** The compiler and the machine, in C: app/src/main/cpp/host.c. */
final class Native {
    static { System.loadLibrary("twinnative"); }
    private Native() {}

    static final int STORE = 0, FETCH = 1, RESET = 2, CLOCK = 3;

    static native String build(String rom, String pack, String learned);
    static native void owner(String name, String message, int colour, int language, int month, int day);
    static native String start(String rom, String pack, String save, String saveType, String learned, String log, String about);
    static native void setSurface(int screen, Surface surface, int hz);
    static native void picture(int scale, int smooth, boolean soften, int filter, boolean colours, boolean adapt, boolean gpu, int textures);
    static native void effect(int which, int strength, int where, String own);
    static native void play(int fastSpeed, boolean fastMute, int volume, int delay, int rewind, int clockShift);
    static native void direct(boolean on);
    static native void keys(int mask);
    static native void touch(boolean down, int x, int y);
    static native void fastForward(boolean on);
    static native void rewind(boolean on);
    static native void mute(boolean on);
    static native void pause(boolean on);
    static native String state(int what, String path);
    static native int cheats(String[] codes);
    static native void shot(int[] pixels);
    static native void stop();
    static native String stats();
}
