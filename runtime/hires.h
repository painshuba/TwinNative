/* TwinNative: a second, better picture beside the DS's own.
 *
 * The machine draws its 256x192 screens as ever, and nothing here feeds back into it. While this is on,
 * the geometry engine also notes each polygon as the game sent it (clip space, before it is clipped and
 * rounded to whole pixels), and the 2D engine notes what lies before and behind the 3D layer at each
 * pixel. From that another thread draws the 3D layer again at 1 to 8 times the size and puts the 2D
 * layers around it, and can also draw moments between two of the game's frames (hires_draw). */
#ifndef HIRES_H
#define HIRES_H
#include "dsr.h"

struct Nds;
typedef struct Hires Hires;

#define HIRES_MAX 8

typedef struct { const u32 *px; int scale, gpu; } HiresImage;  /* 0xAARRGGBB, 256 * scale by 192 * scale; gpu: px is NULL and hires_paint finishes it */

typedef struct {
    int scale;          /* the 3D layer: 1 to HIRES_MAX */
    int smooth;         /* draw moments between the game's 3D frames; the picture is then later by one 3D frame */
    int soften;         /* round off the 2D layers' stairs (Scale2x, twice) */
    int gpu;            /* have the graphics chip draw, where it can */
    int textures;       /* 1, 2: smoothed (TX_* in hires_gl.h), by the graphics chip only */
} HiresOptions;

/* Both NULL when there is no memory. The machine's thread: */
Hires *hires_create(int threads);
void hires_attach(struct Nds *s, Hires *h);     /* from the next frame on; NULL stops it */
void hires_time(Hires *h, s64 frame_end_ns);    /* before the lines of a picture: when it is due */

/* One other thread. Draws the picture for the moment `now` (without smooth: the latest frame) for the top and
 * bottom screen; the pixels stay valid until the next call. 0 when it would be the last one again. */
int hires_draw(Hires *h, s64 now_ns, const HiresOptions *o, HiresImage out[2]);
/* The same thread, after hires_draw: the 3D layer of the frame the machine is making now is known already, so it is drawn
 * while there is time, and that frame's hires_draw finds it done. 1 when it drew something. Nothing to do with smooth. */
int hires_ahead(Hires *h, const HiresOptions *o);
/* Finishing a picture on the graphics chip. */
typedef struct {
    int screen;
    const u32 *px; int scale;           /* the picture when it is not one of the chip's own (gpu set): 0xAARRGGBB, 256 * scale by 192 * scale */
    int size, filter, colours;          /* pixels a DS pixel (a multiple of the scale) and host.c's filter: without an effect */
    int effect; float strength, time;   /* EF_* in hires_gl.h; 0 to 1; seconds, for a player's own */
    int w, h;                           /* with an effect: the target's size, best the display's own */
    void *hardware; int *fence;         /* an AHardwareBuffer, and a fence to wait for (-1: none); or, when NULL: */
    u32 *out; int stride;
} HiresPaint;
int hires_paint(Hires *h, const HiresPaint *p);     /* 0 when it failed, or there is no chip for it */
/* The source of the player's own effect; NULL for none. What is wrong with it goes to `why` when it is first used. */
void hires_own_effect(Hires *h, const char *source);
int hires_effect(Hires *h, int effect);             /* can it be used? Made ready on the first call */
const char *hires_effect_error(Hires *h);           /* "" when all is well */
void hires_rest(Hires *h);           /* nothing was painted for a while: keep no hardware buffers */
int hires_straight(Hires *h);        /* `hardware` works */
/* -1: the graphics chip was asked for and can't; 0: not used; 1: used. ms: its time for a picture, 0 when not known. The drawing thread only. */
int hires_gpu(Hires *h, double *ms, const char **name);
/* For the display: 3D frames a second the game makes (0: no 3D), and what share of its polygons were followed. */
void hires_info(Hires *h, int *fps3d, int *matched_pct);

/* ---- the machine's side ---- */
typedef struct { s32 x, y, z, w, s, t; u8 r, g, b; } HiVertex;
void hires_polygon(Hires *h, const HiVertex *v, int n, u32 id, u32 attr, u32 tex, u32 pltt, u32 viewport, int shown);
void hires_swap(struct Nds *s, u32 swap_bits);  /* the list goes to the renderer */
void hires_shown(struct Nds *s);                /* line 191: the picture is complete */
void hires_frame(struct Nds *s, int drawn);     /* line 262: the next one's 3D state is known */
/* What the 2D engine found for a line with the 3D layer: per pixel */
enum { HK_FINAL, HK_FRONT, HK_ALPHA, HK_UP, HK_DOWN, HK_BEHIND, HK_OVER };
typedef struct {
    u16 *without;       /* the colour with no 3D pixel there */
    u16 *other;         /* the layer it blends with, or (HK_OVER) the colour with a 3D pixel behind */
    u8 *kind, *ea, *eb;
} HiLine;
int hires_line(Hires *h, int line, HiLine *l);  /* 0: not wanted */
void hires_line_done(Hires *h, int line, int screen, u32 hofs, u32 master_mode, u32 master_factor);
#endif
