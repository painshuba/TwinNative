/* The high resolution picture: at 1x it must be the DS's own (but for edges, which the DS rounds), at any
 * size it must show the same scene, and in-between frames must lie between. Draws scenes through the
 * machine's own ports. test_hires [folder for pictures] */
#include <math.h>
#include <pthread.h>
#include <unistd.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include "../runtime/nds.h"
static Nds *s; static Hires *h; static s64 due = 1000000000;
#define FR 16715114LL
static void io32(u32 o, u32 v) { if (!gpu3d_io_write(s, 0, o, 4, v)) memcpy(&s->io[0][o], &v, 4); }
static void io16(u32 o, u32 v) { if (!gpu3d_io_write(s, 0, o, 2, v)) memcpy(&s->io[0][o], &v, 2); }
static void gx(u32 c, u32 v) { io32(0x400 + c * 4, v); }
static u32 fx(double v) { return (u32)(s32)lrint(v * 4096); }
static void mtx(const double *m) { for (int i = 0; i < 16; i++) gx(0x16, fx(m[i])); }
static void vtx(double x, double y, double z) { gx(0x23, (fx(x) & 0xFFFF) | fx(y) << 16); gx(0x23, fx(z) & 0xFFFF); }
static void uv(int u, int v) { gx(0x22, ((u32)(u * 16) & 0xFFFF) | (u32)(v * 16) << 16); }
static u32 texparam(int off, int fmt, int ls, int lt, int rep) { return (u32)off / 8 | (rep ? 3u << 16 : 0) | (u32)ls << 20 | (u32)lt << 23 | (u32)fmt << 26 | 1u << 29; }
static void cube(double cx, double cy, double cz, double r, double spin, u32 attr) {
    gx(0x11, 0);
    double c = cos(spin), n = sin(spin), m[16] = {c, 0, n, 0, 0, 1, 0, 0, -n, 0, c, 0, cx, cy, cz, 1};
    for (int i = 0; i < 16; i++) gx(0x18, fx(m[i]));
    static const int f[6][4][3] = {{{-1,-1,1},{1,-1,1},{1,1,1},{-1,1,1}},{{1,-1,-1},{-1,-1,-1},{-1,1,-1},{1,1,-1}},{{1,-1,1},{1,-1,-1},{1,1,-1},{1,1,1}},{{-1,-1,-1},{-1,-1,1},{-1,1,1},{-1,1,-1}},{{-1,1,1},{1,1,1},{1,1,-1},{-1,1,-1}},{{-1,-1,-1},{1,-1,-1},{1,-1,1},{-1,-1,1}}};
    static const u16 col[6] = {0x7FFF, 0x5294, 0x421F, 0x43E8, 0x7E10, 0x3DEF};
    gx(0x29, attr); gx(0x40, 1);
    for (int i = 0; i < 6; i++) { gx(0x20, col[i]); for (int k = 0; k < 4; k++) { uv((k == 1 || k == 2) * 32, (k < 2) * 32); vtx(f[i][k][0] * r, f[i][k][1] * r, f[i][k][2] * r); } }
    gx(0x41, 0); gx(0x12, 1);
}
static void scene(double t, int kind) {
    gx(0x10, 0); double p = 1.6, m[16] = {p * .75, 0, 0, 0, 0, p, 0, 0, 0, 0, -1.02, -1, 0, 0, -0.4, 0}; mtx(m);
    gx(0x10, 2); gx(0x15, 0);
    gx(0x60, 0xBFFF0000);
    gx(0x2A, texparam(0, 3, 2, 2, 1)); gx(0x2B, 0);
    gx(0x29, 0x1F0000 | 0xC0 | 1u << 24 | (kind == 2 ? 0x8000 : 0)); gx(0x40, 1);        /* the floor, in tiles that all have the same coordinates */
    for (int z = 0; z < 8; z++) for (int x = 0; x < 8; x++) {
        gx(0x11, 0); gx(0x1C, fx(x * 2 - 8 - t)); gx(0x1C, fx(-1.2)); gx(0x1C, fx(-2 - z * 2.0));
        gx(0x40, 1); gx(0x20, 0x7FFF); uv(0, 0); vtx(0, 0, 0); uv(32, 0); vtx(2, 0, 0); uv(32, 32); vtx(2, 0, -2); uv(0, 32); vtx(0, 0, -2);
        gx(0x12, 1);
    }
    cube(-1.2 - t, 0, -5, .8, .5 + t, 0x1F0000 | 0x80 | 2u << 24);
    cube(1.5 - t, -.3, -7, .9, .2, 0x1F0000 | 0x80 | 10u << 24);
    if (kind == 1) cube(0.1 - t, .1, -3.6, .5, .8, 14u << 16 | 0x80 | 5u << 24);           /* glass */
    gx(0x2A, 0); gx(0x29, 0x1F0000 | 0xC0 | 3u << 24); gx(0x40, 0); gx(0x20, 0x001F);          /* a line */
    gx(0x11, 0); gx(0x1C, fx(-t)); gx(0x1C, 0); gx(0x1C, 0); vtx(-1, 1, -4); vtx(1, 1.3, -4); vtx(1, 1.3, -4); gx(0x12, 1);
    gx(0x50, kind == 3 ? 2 : 0);
}
static void run(void) { due += FR; hires_time(h, due); nds_run_frame(s); }
static void ppm(const char *dir, const char *name, HiresImage im) {
    char p[300]; snprintf(p, sizeof p, "%s/%s.ppm", dir, name); FILE *f = fopen(p, "wb"); if (!f) return; int w = 256 * im.scale, hh = 192 * im.scale;
    fprintf(f, "P6 %d %d 255\n", w, hh); for (int i = 0; i < w * hh; i++) { u8 c[3] = {(u8)(im.px[i] >> 16), (u8)(im.px[i] >> 8), (u8)im.px[i]}; fwrite(c, 1, 3, f); } fclose(f);
}
static int far_off(u32 a, u32 b, int tol) { for (int k = 0; k < 24; k += 8) if (abs((int)(a >> k & 255) - (int)(b >> k & 255)) > tol) return 1; return 0; }
/* share of pixels that are neither the DS's nor one of its neighbours' */
static double differs(const u32 *ds, HiresImage im, int near) {
    int bad = 0, n = im.scale;
    for (int y = 0; y < 192; y++) for (int x = 0; x < 256; x++) {
        u32 c = im.px[(y * n + n / 2) * 256 * n + x * n + n / 2]; int ok = 0;
        for (int dy = -near; dy <= near && !ok; dy++) for (int dx = -near; dx <= near && !ok; dx++) if (y + dy >= 0 && y + dy < 192 && x + dx >= 0 && x + dx < 256) ok = !far_off(c, ds[(y + dy) * 256 + x + dx], 12);
        bad += !ok;
    }
    return 100.0 * bad / (256 * 192);
}
static double red_x(HiresImage im) { double sx = 0, n = 0; int w = 256 * im.scale; for (int y = 0; y < 192 * im.scale; y++) for (int x = 0; x < w; x++) { u32 c = im.px[y * w + x]; if ((c >> 16 & 255) > 200 && (c >> 8 & 255) < 40 && (c & 255) < 40) { sx += x; n++; } } return n ? sx / n / im.scale : -1; }

static void *play(void *n) { for (int f = 0; f < *(int *)n; f++) { if (f % 2 == 0) scene(f * 0.01, f % 3); run(); usleep(500); } *(int *)n = 0; return 0; }

int main(int argc, char **argv) {
    const char *dir = argc > 1 ? argv[1] : 0; int bad = 0;
    static u8 rom[0x8000]; s = nds_create(rom, sizeof rom); h = hires_create(4);
    s->arm9.stop = s->arm7.stop = 1; s->powcnt1 = 0x820F;
    /* texture, palette and a 2D layer, through the banks */
    extern u8 *vram_texslot[4], *vram_texpal[8];
    s->vramcnt[0] = 0x83; s->vramcnt[4] = 0x83; nds_remap(s);
    if (!vram_texslot[0] || !vram_texpal[0]) { printf("FAILED: texture banks not mapped\n"); return 1; }
    for (int y = 0; y < 32; y++) for (int x = 0; x < 32; x += 2) vram_texslot[0][(y * 32 + x) / 2] = (u8)((((x / 8 + y / 8) & 1) + 1) * 0x11 + (y % 8 == 0 ? 0x22 : 0));
    static const u16 pal[8] = {0, 0x2529, 0x5EF7, 0x03FF, 0x7C1F, 0, 0, 0}; memcpy(vram_texpal[0], pal, sizeof pal);
    io32(0, 0x10000 | 0x108); memcpy(&s->pal[0], &(u16){0x3DA8}, 2);
    io32(0x350, 0x3F000000); io16(0x354, 0x7FFF); io32(0x358, 0x001F5294); io16(0x35C, 0x6000); for (int i = 0; i < 32; i++) gpu3d_io_write(s, 0, 0x360 + (u32)i, 1, (u32)i * 4);
    for (int i = 0; i < 8; i++) io16(0x330 + 2 * (u32)i, 0x0010);
    static const struct { const char *name; int kind; u32 disp, bld, alpha, bright; } c[] = {
        {"plain", 0, 0x01, 0, 0, 0}, {"glass", 1, 0x09, 0, 0, 0}, {"fog", 2, 0x81, 0, 0, 0}, {"edges", 0, 0x21, 0, 0, 0}, {"blended", 1, 0x09, 0x2041, 0, 0}, {"faded", 1, 0x09, 0, 0, 0x4008}, {"darkened", 0, 0x01, 0xC1, 0, 0}, {"w-buffer", 3, 0x09, 0, 0, 0}};
    for (unsigned i = 0; i < sizeof c / sizeof *c; i++) {
        hires_attach(s, h); io16(0x60, c[i].disp); io16(0x50, c[i].bld); io16(0x54, 7); io16(0x6C, c[i].bright);
        for (int f = 0; f < 4; f++) { scene(0, c[i].kind); run(); }
        HiresImage im[2]; HiresOptions o = {1, 0, 0}; int top = 0;
        hires_draw(h, due, &o, im); double d0 = differs(s->fb[top], im[top], 0), d1 = differs(s->fb[top], im[top], 1);
        if (dir) { ppm(dir, "ds", (HiresImage){s->fb[top], 1}); char n[40]; snprintf(n, sizeof n, "%s_1x", c[i].name); ppm(dir, n, im[top]); snprintf(n, sizeof n, "%s_ds", c[i].name); ppm(dir, n, (HiresImage){s->fb[top], 1}); }
        double worst = 0; for (o.scale = 2; o.scale <= 8; o.scale++) { hires_draw(h, due, &o, im); if (im[top].scale != o.scale) { printf("FAILED: %s: scale %d\n", c[i].name, im[top].scale); bad = 1; } double e = differs(s->fb[top], im[top], 1); if (e > worst) worst = e; if (dir && o.scale == 4) { char n[40]; snprintf(n, sizeof n, "%s_4x", c[i].name); ppm(dir, n, im[top]); } }
        int ok = d1 < 3.3 && worst < 3.3;      /* the floor's far tiles are finer than a pixel, and the DS rounds corners to whole pixels */ bad |= !ok;
        printf("%s %-9s at 1x %.2f%% of pixels differ from the DS's (%.2f%% beyond a neighbour); at 2x-8x up to %.2f%%\n", ok ? "  ok  " : "FAILED", c[i].name, d0, d1, worst);
    }
    /* a game with 3D at 30 a second: between two of its frames things must be on their way */
    io16(0x60, 0x01); io16(0x50, 0); io16(0x6C, 0);
    double at[3] = {0}; int steps = 0, order = 1; double prev = 1e9; HiresOptions o = {2, 120, 0}; HiresImage im[2];
    for (int f = 0; f < 60; f++) {
        if (f % 2 == 0) scene(f * 0.02 - 0.6, 0);
        run();
        for (int k = 0; k < 2; k++) {
            int news = hires_draw(h, due + k * FR / 2, &o, im);
            if (f > 40 && news) { double x = red_x(im[0]); if (x > prev + 0.02) order = 0; if (prev < 1e8 && prev - x > 0.05) { steps++; at[0] += prev - x; if (prev - x > at[1]) at[1] = prev - x; } prev = x; }
        }
    }
    int fps, pct; hires_info(h, &fps, &pct);
    int ok = order && steps >= 34 && at[1] < at[0] / steps * 1.6 && fps == 30 && pct > 90; bad |= !ok;
    printf("%s in-between frames: %d even steps (mean %.2f, largest %.2f pixels) where the game made 9; %d%% of polygons followed, 3D at %d a second\n", ok ? "  ok  " : "FAILED", steps, at[0] / steps, at[1], pct, fps);
    /* the machine and the picture on their own threads, as in the app, with the options changing */
    { int n = 200, pics = 0, early = 0; pthread_t th; pthread_create(&th, 0, play, &n); for (int k = 0; k < 400; k++) { o = (HiresOptions){1 + k / 40 % 4, k / 100 % 2 ? 120 : 0, k / 60 % 2}; pics += hires_draw(h, 1000000000 + (s64)k * FR, &o, im); early += hires_ahead(h, &o); usleep(300); } pthread_join(th, 0); if (pics < 20 || !early) { printf("FAILED: %d pictures from a running game, %d drawn ahead\n", pics, early); bad = 1; } else printf("  ok   %d pictures while the game ran on another thread, %d times drawn ahead\n", pics, early); }
    /* the 3D layer is kept between frames and drawn ahead: the picture must be the one drawn afresh */
    {
        static u32 kept[256 * 192 * 16]; int ahead = 0, same = 1; size_t len = sizeof kept;
        for (int f = 0; f < 24; f++) {
            if (f % 3 == 0) scene(f * 0.03 - 0.4, f / 6 % 4);
            run();
            o = (HiresOptions){4, 0, 0}; hires_draw(h, due, &o, im);
            if (im[0].scale == 4) {
                memcpy(kept, im[0].px, len);
                o.scale = 2; hires_draw(h, due, &o, im); o.scale = 4; hires_draw(h, due, &o, im);
                same &= !memcmp(kept, im[0].px, len);
            }
            ahead += hires_ahead(h, &o);
        }
        if (!same || ahead < 6 || ahead > 10) { printf("FAILED: a kept layer %s, drawn ahead %d times\n", same ? "is right" : "differs", ahead); bad = 1; } else printf("  ok   the 3D layer is kept and drawn ahead: %d times in 24 frames, and always the right one\n", ahead);
    }
    /* softened 2D and odd moments: nothing to compare, but every size must come out whole */
    for (int q = 1; q <= 8; q++) for (int soft = 0; soft < 2; soft++) { o = (HiresOptions){q, 60 * (q & 1), soft}; run(); hires_draw(h, due - 5 * FR * (q % 3), &o, im); if (im[0].scale % q || im[0].scale > 8 || !im[1].px) { printf("FAILED: %dx softened %d gives %dx\n", q, soft, im[0].scale); bad = 1; } }
    if (dir) {
        struct timespec a, b; for (int q = 1; q <= 8; q++) { o = (HiresOptions){q, 0, 0}; clock_gettime(CLOCK_MONOTONIC, &a); for (int k = 0; k < 20; k++) { o.soften = k & 1; o.soften = 0; o.smooth = 0; run(); hires_draw(h, due, &o, im); } clock_gettime(CLOCK_MONOTONIC, &b); printf("       %dx: %.1f ms a picture, the machine's frame included\n", q, ((double)(b.tv_sec - a.tv_sec) * 1e3 + (double)(b.tv_nsec - a.tv_nsec) * 1e-6) / 20); }
    }
    return bad;
}
