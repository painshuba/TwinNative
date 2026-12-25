/* Save states, reset, rewind, cheat codes and the owner's settings, on the compiled test ROM: after going
 * back, the machine must do exactly what it did before. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "../aot/aot.h"
#include "../runtime/nds.h"
#include "../runtime/state.h"
#include "../runtime/cheat.h"
#ifndef __aarch64__
#include "a64sim.h"
#endif
static u64 fnv(u64 h, const void *p, size_t n) { const u8 *b = p; while (n--) h = (h ^ *b++) * 0x100000001B3ull; return h; }
static int bad;
static void need(int ok, const char *what) { if (!ok) { printf("FAILED: %s\n", what); bad = 1; } }
static u8 *file(const char *path, u32 *len) { FILE *f = fopen(path, "rb"); if (!f) exit(2); fseek(f, 0, 2); *len = (u32)ftell(f); rewind(f); u8 *b = calloc(1, *len + 8); if (fread(b, 1, *len, f) != *len) exit(2); fclose(f); return b; }

static Pack pack; static u8 *rom; static u32 rom_len;
static Nds *boot(void) {
    Nds *s = nds_create(rom, rom_len);
    nds_option(s, "--rtc", "2026-01-02T03:04:05");
    nds_option(s, "--save-type", "eeprom64k");
    pack_attach(&pack, &s->arm9, &s->arm7);
    nds_direct_boot(s, pack.arm9, pack.arm9_len);
    return s;
}
/* all a player could notice, and all the game could */
static u64 frame(Nds *s, int n) {
    s16 snd[2048];
    s->keys = (u16)(n / 7 % 5 == 0 ? 1 << (n / 35 % 12) : 0);
    s->touch_down = n / 11 % 3 == 0; s->touch_x = n * 5 % 256; s->touch_y = n * 3 % 192;
    nds_run_frame(s);
    u64 h = fnv(0xCBF29CE484222325ull, s->fb, sizeof s->fb);
    for (u32 k; (k = nds_audio_take(s, snd, 1024)) != 0;) h = fnv(h, snd, k * 4);
    h = fnv(h, s->ram, 0x400000); h = fnv(h, s->vram, 0xA4000); h = fnv(h, s->wram7, sizeof s->wram7); h = fnv(h, &s->time, 8);
    return fnv(fnv(h, s->arm9.r, 64), s->arm7.r, 64);
}
enum { N = 90 };
int main(int argc, char **argv) {
    u32 plen; char err[200];
    if (argc < 3) return 2;
    rom = file(argv[1], &rom_len); (void)plen;
#ifndef __aarch64__
    pack_make_fn = sim_make_fn;
#endif
    if (pack_load(&pack, argv[2], rom, rom_len, err, sizeof err)) { printf("%s\n", err); return 2; }
    static u64 want[N], got[N];
    Nds *s = boot();
    u8 *first = malloc(state_size(s)); u32 first_len = state_write(s, first);
    u8 *at[N] = {0}; u32 len[N];
    for (int i = 0; i < N; i++) { if (i % 10 == 0) { at[i] = malloc(state_size(s)); len[i] = state_write(s, at[i]); } want[i] = frame(s, i); }
    /* back to each point, in this machine and in a new one */
    for (int i = 0; i < N; i += 10) {
        need(state_read(s, at[i], len[i], 0) == 0, "a state loads");
        int same = 1; for (int k = i; k < N && k < i + 25; k++) same &= frame(s, k) == want[k];
        need(same, "the same frames follow a loaded state");
    }
    /* a frame may start at any line: the app's start at 192, where games look at the buttons */
    {
        Nds *a = boot(), *b = boot(); int same = 1; u8 *st = malloc(state_size(a)); u32 sl = 0;
        a->keys = b->keys = 0;
        for (int i = 0; i < 80; i++) { nds_run_frame(a); nds_run_to(b, 192); same &= !memcmp(a->fb, b->fb, sizeof a->fb); if (i < 79) nds_run_to(b, 0); }
        need(same, "the same pictures, whichever line a frame starts at");
        /* a press: how many rounds until it shows */
        int took[2];
        for (int late = 0; late < 2; late++) {      /* 0: rounds from line 192, 1: from line 0 */
            Nds *u = boot(), *v = boot(); int stop = late ? 0 : 192; took[late] = 0;
            nds_run_to(u, stop); nds_run_to(v, stop);
            for (int i = 0; i < 40; i++) { nds_run_to(u, stop); nds_run_to(v, stop); }
            u->keys = 1 << 4;
            for (int i = 1; i < 6 && !took[late]; i++) { nds_run_to(u, stop); nds_run_to(v, stop); if (memcmp(u->fb, v->fb, sizeof u->fb)) took[late] = i; }
        }
        printf("       a press shows after %d round from line 192, %d from line 0\n", took[0], took[1]);
        need(took[0] == 1 && took[1] == 2, "a press shows in the picture made right after it");
        sl = state_write(b, st); for (int i = 0; i < 5; i++) nds_run_to(b, 192);
        Nds *c = boot(); need(state_read(c, st, sl, 0) == 0 && c->vcount == 191, "a state from line 192 loads and knows where it stood");
        for (int i = 0; i < 5; i++) nds_run_to(c, 192);
        need(!memcmp(b->fb, c->fb, sizeof b->fb) && !memcmp(b->ram, c->ram, 0x400000) && b->time == c->time, "and goes on from there");
        /* the clock goes with the player's time where the machine goes with the display */
        rtc_hold(b, 0); u64 t0 = b->time - b->rtc.tick; int held = rtc_hold(b, 1000); need(held && b->time - b->rtc.tick == t0 - 1000 && rtc_hold(b, -1000) && b->time - b->rtc.tick == t0 && !rtc_hold(b, 40000000), "the clock can be held");
        free(st);
    }
    Nds *t = boot();
    for (int i = 0; i < 7; i++) frame(t, i + 40);
    need(state_read(t, at[50], len[50], 0) == 0, "a state loads into another machine");
    { int same = 1; for (int k = 50; k < N; k++) same &= frame(t, k) == want[k]; need(same, "the same frames follow there"); }
    /* the save chip: rolled back by a state, kept by a reset */
    u32 v; save_io_read(t, 0, 0x1A0, 2, &v);
    save_io_write(t, 0, 0x1A0, 2, 0xA000); save_io_write(t, 0, 0x1A2, 2, 0);
    need(t->save.ready && t->save.size == 65536, "the chip is set up");
    memset(t->save.mem, 0x11, 65536);
    u8 *z = malloc(state_size(t)); u32 zl = state_write(t, z);
    memset(t->save.mem, 0x22, 65536); t->save.dirty = 0;
    need(!state_read(t, z, zl, 0) && t->save.mem[5] == 0x11 && t->save.dirty, "a state brings its save along");
    need(!state_read(t, first, first_len, 1) && t->save.mem[5] == 0x11 && t->save.size == 65536, "a reset keeps the save");
    { int same = 1; for (int k = 0; k < 30; k++) same &= frame(t, k) == want[k]; need(same, "a reset starts the game again"); }
    /* damaged ones change nothing */
    u8 *c = malloc(zl); memcpy(c, z, zl); c[9] ^= 1; need(state_read(t, c, zl, 0) == -1, "another version is refused");
    need(state_read(t, z, zl - 1, 0) == -1 && state_read(t, z, 3, 0) == -1, "a short one is refused");
    memcpy(c, z, zl); c[20] ^= 1; need(state_read(t, c, zl, 0) == -2, "another game's is refused");
    /* rewind */
    need(!state_read(s, first, first_len, 0), "back to the start");
    Rewind *r = rewind_create(200u << 20, 12);
    for (int i = 0; i < N; i++) { if (i % 5 == 0) rewind_push(r, s); got[i] = frame(s, i); }
    need(!memcmp(got, want, sizeof got), "taking rewind steps changes nothing");
    need(rewind_steps(r) == 13, "the oldest steps go");
    size_t bytes = rewind_bytes(r);
    int steps = 0;
    for (int i = N - 5; rewind_pop(r, s); i -= 5, steps++) {
        u8 *now = malloc(state_size(s)); u32 l = state_write(s, now);
        need(frame(s, i) == want[i] && frame(s, i + 1) == want[i + 1], "each step back is the frame it was");
        need(!state_read(s, now, l, 0), "reload"); free(now);
    }
    need(steps == 13 && !rewind_steps(r), "all steps were there");
    Rewind *q = rewind_create(14u << 20, 50);
    for (int i = 0; i < 60; i++) { rewind_push(q, s); frame(s, i); need(q && rewind_bytes(q) < 32u << 20, "rewind stays within its memory"); }
    rewind_free(q); rewind_free(r);
    /* frames nobody looks at: the game goes on the same, and the frames that are shown are the same */
    need(!state_read(s, first, first_len, 0), "the start again");
    {
        int looked = 0, ok_fb = 1, ok_ram = 1; static u32 fb[N][2][256 * 192]; static u64 ram[N];
        for (int pass = 0; pass < 2; pass++) {
            state_read(s, first, first_len, 0); s->skip = s->skip_next = 0;
            for (int i = 0; i < N; i++) {
                s->skip = s->skip_next; s->skip_next = pass && (i * 7 % 5 != 1);
                frame(s, i);
                u64 h = fnv(0xCBF29CE484222325ull, s->ram, 0x400000); h = fnv(h, s->vram, 0xA4000); h = fnv(h, s->arm9.r, 64); h = fnv(h, s->bgref, sizeof s->bgref);
                if (!pass) { ram[i] = h; memcpy(fb[i], s->fb, sizeof fb[i]); }
                else { ok_ram &= h == ram[i]; if (!s->skip) { looked++; ok_fb &= !memcmp(fb[i], s->fb, sizeof fb[i]); } }
            }
        }
        s->skip = s->skip_next = 0;
        need(ok_ram && ok_fb && looked > 10 && looked < N / 2, "skipping the drawing changes nothing else");
    }
    /* cheat codes */
    Cheats h = {0}; u32 *m = (u32 *)(s->ram + 0x300000);
#define RUN(...) do { cheat_clear(&h); need(cheat_add(&h, __VA_ARGS__) > 0, "a code is read"); cheat_run(&h, s); } while (0)
    memset(m, 0, 4096); RUN("02300000 12345678\n12300004 0000ABCD 22300006 000000EF"); need(m[0] == 0x12345678 && m[1] == 0x00EFABCD, "writes");
    RUN("52300000 12345678 02300008 00000001 D0000000 00000000 52300000 00000000 02300008 00000002 D2000000 00000000 0230000C 00000003"); need(m[2] == 1 && m[3] == 3, "conditions");
    RUN("92300004 00FFAB00 02300010 00000007 D2000000 00000000 92300004 0000AB00 02300010 00000008"); need(m[4] == 7, "masked 16-bit conditions");
    m[8] = 0x02300100; RUN("B2300020 00000000 00000004 00000055 D3000000 02300200 D5000000 00000009 C0000000 00000003 D6000000 00000000 D4000000 00000001 D1000000 00000000 D2000000 00000000 02300024 00000066");
    need(m[65] == 0x55 && m[128] == 9 && m[129] == 10 && m[130] == 11 && m[131] == 12 && m[132] == 0 && m[9] == 0x66, "pointers and loops");
    RUN("E2300300 0000000A 44332211 88776655 0000AA99 00000000 02300030 00000077"); need(m[192] == 0x44332211 && m[194] == 0xAA99 && m[12] == 0x77, "copies");
    RUN("52300000 00000000 E2300300 0000000A 00000000 D0000000 00000000 00000000 D0000000 00000000 02300034 00000088"); need(m[192] == 0x44332211 && m[13] == 0x88, "a skipped copy's data is not run");
    cheat_clear(&h); need(cheat_add(&h, "0230000 00000001") == -1 && cheat_add(&h, "02300000") == -1 && cheat_add(&h, "none") == -1 && !h.n, "wrong text is refused");
    { u32 x = 99; for (int i = 0; i < 300; i++) { cheat_clear(&h); for (int k = 0; k < 40; k++) { char b[40]; x = x * 1664525 + 1013904223; u32 y = x * 1664525 + 1013904223; x = y; snprintf(b, sizeof b, "%08X %08X", (x ^ y << 7) % 3 ? x : x & 0x0FFFFFFF, y >> (y % 31)); cheat_add(&h, b); } cheat_run(&h, s); } }
    /* the owner */
    u16 name[] = {'I', 'a', 'n'}, msg[] = {'H', 'i'};
    firmware_owner(s, name, 3, msg, 2, 11, 3, 12, 25);
    u8 *u = s->fw.data + FW_USER_SETTINGS + 0x100; u16 crc = 0xFFFF;
    for (int i = 0; i < 0x70; i++) { crc ^= u[i]; for (int b = 0; b < 8; b++) crc = (u16)(crc & 1 ? crc >> 1 ^ 0xA001 : crc >> 1); }
    need(u[2] == 11 && u[3] == 12 && u[4] == 25 && u[6] == 'I' && u[0x1A] == 3 && u[0x1C] == 'H' && u[0x50] == 2 && (u[0x64] & 7) == 3 && (u[0x72] | u[0x73] << 8) == crc, "the owner's settings");
    if (!bad) printf("ok: states (%.1f MB) go back exactly, in this and a new machine; 12 rewind steps in %.1f MB; reset, cheat codes and owner settings\n", first_len / 1048576.0, bytes / 1048576.0);
    return bad;
}
