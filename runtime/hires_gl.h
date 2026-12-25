/* TwinNative: the enlarged 3D layer and the finished picture, drawn by the graphics chip (OpenGL ES 3).
 * hires.c decides what is drawn; the shaders do the arithmetic of its software renderer. One thread, the drawing one. */
#ifndef HIRES_GL_H
#define HIRES_GL_H
#include "dsr.h"
#include "hires.h"

typedef struct Gl Gl;
/* The DS blends a polygon's values down its edges and then across each row, which for four corners is not what a chip does with two
 * triangles. So a vertex carries what the left and the right edge have on its row, and the shader goes across. l and r: z, iw,
 * r, g, b, s, t, x; the same twice where the corner's own values will do (triangles, and whatever is as flat as one). */
typedef struct { float x, y, l[8], r[8]; u32 attr, tex, pltt, flags;   /* pltt: the palette, and above its 13 bits gl_texture's place */
    u32 box[2];                         /* the texels it may take neighbours from, for smoothing: first | last << 16 along s, and along t */
} GlVertex;
enum { GF_WIRE = 1, GF_MASK = 2, GF_WBUF = 4, GF_EDGE = 8, GF_TEX = 16, GF_REAR = 32 };

/* The state a 3D layer is drawn with: texture and palette memory in pages of 1 KB with a number that changes with them. loose: some texture has no place on the sheet. */
enum { TX_SHARP, TX_SMOOTH, TX_CRISP };        /* textures: as they are, blended between texels, or that but with outlines kept and rounded */
typedef struct { int n, textures, loose; u32 disp3d; const u8 *regs, *tex, *pal; const u32 *texver, *palver; } GlState;
/* What the 2D engines found for a frame (hires.c's Shot). */
typedef struct {
    const u16 *without, *other; const u8 *kind, *ea, *eb;
    const u8 *lines, *screen, *mbm, *mbf; const u16 *hofs;
    const u32 *fb[2], *soft[2];         /* soft: 1024 by 768 each, or NULL */
    int m;                              /* the picture's scale, a multiple of the layer's */
} GlFrame;

Gl *gl_create(char *why, u32 len);      /* NULL, and why, when this device cannot do it */
/* Unpacked textures lie on one large sheet, so that the shader reads a texel at once. Puts one there (r, g, b of 6 bits, alpha of 5, from
 * the lowest) and returns its place; 0 when the sheet is full: the shader then unpacks it itself. `sheet` goes up when all places are void. */
u32 gl_texture(Gl *g, const u32 *px, int w, int h, u32 place);         /* place: 0, or where it was, when only its texels changed */
u32 gl_sheet(Gl *g);                    /* once before a layer; changes when the sheet was cleared */
extern int gl_no_sheet;                 /* for the tests: as if the sheet were full */
int gl_layer(Gl *g, const GlState *s, const GlVertex *v, u32 n);        /* 0 when it failed: use the other renderer from then on */
void gl_frame(Gl *g, const GlFrame *f);
enum { EF_NONE, EF_LCD, EF_CRT, EF_GLOW, EF_VIVID, EF_SHARPEN, EF_OLD, EF_OWN, EF_COUNT };
int gl_paint(Gl *g, const HiresPaint *p);       /* hires_paint; the chip's own picture is `screen` of the last gl_frame */
void gl_own_effect(Gl *g, const char *source);
int gl_effect(Gl *g, int effect);
const char *gl_effect_error(Gl *g);
int gl_straight(Gl *g);                 /* hardware buffers work */
double gl_ms(Gl *g);                    /* the chip's time for a picture, layer included, of late; 0: not known */
const char *gl_name(Gl *g);
void gl_rest(Gl *g);                    /* lets go of the hardware buffers it knows: they come back by themselves */
#endif
