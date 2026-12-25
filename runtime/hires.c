/* TwinNative: the high resolution picture (hires.h).
 *
 * The pixel rules (depth tests, polygon modes, translucency by polygon ID, shadows, fog, edge marking) are
 * gpu3d_render.c's; what differs is that vertices keep their fractions, that rows and columns are finer,
 * and that attributes are interpolated in floating point. There is no anti-aliasing step: more pixels do that.
 *
 * In-between frames. A game sends the same model coordinates each frame and changes the matrices, so a
 * polygon is recognised in the next frame by its model coordinates; among equal ones (trees, sprites) the
 * nearest is taken. Its clip-space corners are then moved along a straight line. Polygons without a match,
 * and scenes that change altogether, stay as the game drew them until its next frame. */
#include <math.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include "nds.h"
#include "hires.h"

extern u8 *vram_texslot[4], *vram_texpal[8];

#include "hires_gl.h"
#define W SCREEN_W
#define H SCREEN_H
#define NSHOT 10
#define NGEO 10
#define HPOLYS 6144
#define TEXSZ 0x80000u
#define PALSZ 0x20000u
#define PAGE 1024u
#define TEXPG (TEXSZ / PAGE)
#define PALPG (PALSZ / PAGE)

typedef struct { u32 attr, tex, pltt, view, id; u8 n, shown; HiVertex v[4]; } HPoly;
typedef struct {
    u32 seq;            /* 0: never filled */
    u32 first;          /* the frame that showed it first */
    u32 swap, n;
    HPoly p[HPOLYS];
} Geo;

typedef struct {
    u32 frame;          /* 0: empty */
    s64 time;
    u32 geo;            /* the 3D layer's polygon list */
    int has3d;
    u16 disp3d;
    u8 regs[0x100];
    u8 lines[H], screen[H], mbm[H], mbf[H];
    u16 hofs[H];
    u16 without[W * H], other[W * H];
    u8 kind[W * H], ea[W * H], eb[W * H];
    u32 fb[2][W * H];
    u32 texver[TEXPG], palver[PALPG];
    u8 tex[TEXSZ + 4], pal[PALSZ + 4];
} Shot;

typedef struct { u32 key[3]; u32 sum, psum, span; u32 *px; u32 bytes, used, place, sheet; int sw, sh, stale; } Tex;     /* sw, sh: log2 of the stored size */
#define NTEX 1024
#define TEX_BUDGET (96u << 20)

/* a polygon ready to draw: corners on the enlarged screen, attributes over w */
typedef struct { float x, y, z, iw, r, g, b, s, t; } RV;
typedef struct {
    u32 attr, id, alpha;
    int mode, mask, wire, wbuf, edge, persp;
    const u32 *tex; int shift; s32 ms, mt; int cs, ct;      /* mask, or clamp to it */
    int n, y0, y1;
    RV v[10];
    u32 rtex, rpltt, box[2];                        /* as sent, for the graphics chip */
} RP;

typedef struct { pthread_mutex_t mu; pthread_cond_t wake, done; void (*fn)(void *, int); void *arg; int jobs, next, pending, threads; } Pool;

struct Hires {
    pthread_mutex_t mu;             /* the rings and what follows up to here */
    Shot *shot[NSHOT]; Geo *geo[NGEO];
    u32 frame, seq;                 /* the last published frame and list */
    u32 ahead;                      /* the frame being made, once its 3D state is noted; 0: none */
    u32 rd_frame, rd_geo;           /* what hires_draw reads now: that frame, and lists from rd_geo to rd_geo + 1; 0: nothing */
    /* the machine's thread only */
    Shot *cur; Geo *build;
    u32 cur_frame, build_seq, ver;
    int building;
    s64 due;
    u32 texver[TEXPG], palver[PALPG];
    u8 *tex, *pal;
    int last_screen; u32 flips;
    /* the drawing thread only */
    Pool pool;
    Tex t[NTEX]; u32 tex_bytes, tick;
    u32 sheet; int loose;                /* the chip's texture sheet the places are on; one has none */
    RP *rp; u32 nrp, crp; u64 *order; u32 corder;
    u32 *color, *pattr; float *depth;
    u32 *out[2], *soft[2], *half;
    s16 match[HPOLYS]; u32 ma, mb; int msum, mall;
    double clock; s64 clock_at; int clock_on;
    /* what color, pattr and depth hold: nothing (geo 0), or this list drawn with this state at this size */
    Gl *gl; int gpu;                /* 0: not tried, 1: works, -1: does not */
    GlVertex *gv; u32 cgv;
    struct { u32 geo; int n, gpu, textures; u16 disp3d; u8 regs[0x100]; u32 texver[TEXPG], palver[PALPG]; } have;
    u32 last_frame, last_geo; float last_t; HiresOptions last_o; HiresImage last_img[2]; int fresh;
    atomic_int fps3d, pct;
};

/* ---- the machine's side ---------------------------------------------------------------------- */
Hires *hires_create(int threads) {
    Hires *h = calloc(1, sizeof *h);
    if (!h) return 0;
    int ok = 1;
    for (int i = 0; i < NSHOT; i++) ok &= (h->shot[i] = calloc(1, sizeof(Shot))) != 0;
    for (int i = 0; i < NGEO; i++) ok &= (h->geo[i] = calloc(1, sizeof(Geo))) != 0;
    size_t big = (size_t)W * H * HIRES_MAX * HIRES_MAX;
    ok &= (h->tex = calloc(1, TEXSZ)) != 0; ok &= (h->pal = calloc(1, PALSZ)) != 0;
    ok &= (h->color = malloc(big * 4)) != 0; ok &= (h->pattr = malloc(big * 4)) != 0; ok &= (h->depth = malloc(big * 4)) != 0;
    for (int i = 0; i < 2; i++) { ok &= (h->out[i] = calloc(big, 4)) != 0; ok &= (h->soft[i] = malloc((size_t)W * H * 16 * 4)) != 0; }
    ok &= (h->half = malloc((size_t)W * H * 4 * 4)) != 0;
    if (!ok) return 0;              /* the process is short of memory: what was taken stays taken, and the picture stays native */
    pthread_mutex_init(&h->mu, 0);
    pthread_mutex_init(&h->pool.mu, 0); pthread_cond_init(&h->pool.wake, 0); pthread_cond_init(&h->pool.done, 0);
    h->pool.threads = threads < 1 ? 1 : threads > 8 ? 8 : threads;
    h->last_screen = -1;
    return h;
}

void hires_attach(Nds *s, Hires *h) {
    if (s->hi && s->hi != h) { s->hi->cur = 0; s->hi->building = 0; }
    s->hi = h;
}
void hires_time(Hires *h, s64 t) { h->due = t; }

void hires_polygon(Hires *h, const HiVertex *v, int n, u32 id, u32 attr, u32 tex, u32 pltt, u32 view, int shown) {
    Geo *g = h->build;
    if (!h->building || g->n >= HPOLYS) return;
    HPoly *p = &g->p[g->n++];
    p->attr = attr; p->tex = tex; p->pltt = pltt; p->view = view; p->id = id; p->n = (u8)n; p->shown = (u8)shown;
    memcpy(p->v, v, sizeof *v * (size_t)n);
}

void hires_swap(Nds *s, u32 bits) {
    Hires *h = s->hi;
    pthread_mutex_lock(&h->mu);
    if (h->building) { h->build->swap = bits; h->build->first = 0; h->build->seq = h->build_seq; h->seq = h->build_seq; }
    u32 next = ++h->build_seq;
    Geo *g = h->geo[next % NGEO];
    /* a slow reader may still have the oldest list: this one is then not noted */
    h->building = !(h->rd_geo && (g->seq == h->rd_geo || g->seq == h->rd_geo + 1));
    if (h->building) { g->seq = 0; g->n = 0; h->build = g; }
    pthread_mutex_unlock(&h->mu);
}

static void pages(u8 *mine, u32 *ver, u32 *v, const u8 *src, u32 off, u32 len) {
    static const u8 zero[PAGE];
    for (u32 o = 0; o < len; o += PAGE) {
        const u8 *p = src ? src + o : zero;
        if (memcmp(mine + off + o, p, PAGE)) { memcpy(mine + off + o, p, PAGE); ver[(off + o) / PAGE] = ++*v; }
    }
}

void hires_shown(Nds *s) {
    Hires *h = s->hi;
    Shot *c = h->cur;
    if (c) {
        memcpy(c->fb, s->fb, sizeof c->fb);
        c->time = h->due;
        /* a game with 3D on both screens draws them in turn and shows a copy on the other: sharpening every
         * second frame would flicker, so such frames stay as they are */
        int scr = -1;
        for (int y = 0; y < H && scr < 0; y++) if (c->lines[y]) scr = c->screen[y];
        h->flips = h->flips << 1 | (scr >= 0 && h->last_screen >= 0 && scr != h->last_screen);
        if (scr >= 0) h->last_screen = scr;
        c->has3d = scr >= 0;
        if (__builtin_popcount(h->flips & 0xFF) >= 2) { memset(c->lines, 0, sizeof c->lines); c->has3d = 0; }
    }
    pthread_mutex_lock(&h->mu);
    h->ahead = 0; h->cur = 0;
    if (c) { c->frame = h->cur_frame; h->frame = h->cur_frame; }
    pthread_mutex_unlock(&h->mu);
}
void hires_frame(Nds *s, int drawn) {
    Hires *h = s->hi;
    Gpu3d *G = &s->g3d;
    pthread_mutex_lock(&h->mu);
    u32 next = ++h->cur_frame;
    Shot *n = h->shot[next % NSHOT];
    h->cur = s->skip_next || (h->rd_frame && n->frame == h->rd_frame) ? 0 : n;
    if (h->cur) n->frame = 0;
    n = h->cur;
    if (n) {
        n->geo = drawn ? h->seq : 0;
        if (n->geo && h->geo[n->geo % NGEO]->seq == n->geo && !h->geo[n->geo % NGEO]->first) h->geo[n->geo % NGEO]->first = next;
    }
    pthread_mutex_unlock(&h->mu);
    if (!n) return;
    memset(n->lines, 0, sizeof n->lines);
    if (!drawn) return;
    for (u32 i = 0; i < 4; i++) pages(h->tex, h->texver, &h->ver, vram_texslot[i], i * 0x20000, 0x20000);
    for (u32 i = 0; i < 8; i++) pages(h->pal, h->palver, &h->ver, vram_texpal[i], i * 0x4000, 0x4000);
    memcpy(n->tex, h->tex, TEXSZ); memcpy(n->pal, h->pal, PALSZ);
    memcpy(n->texver, h->texver, sizeof n->texver); memcpy(n->palver, h->palver, sizeof n->palver);
    memcpy(n->regs, G->regs, sizeof n->regs);
    n->disp3d = G->disp3dcnt;
    pthread_mutex_lock(&h->mu);
    h->ahead = n->geo ? next : 0;
    pthread_mutex_unlock(&h->mu);
}

int hires_line(Hires *h, int y, HiLine *l) {
    Shot *c = h->cur;
    if (!c || !c->geo) return 0;
    l->without = c->without + y * W; l->other = c->other + y * W; l->kind = c->kind + y * W; l->ea = c->ea + y * W; l->eb = c->eb + y * W;
    return 1;
}
void hires_line_done(Hires *h, int y, int screen, u32 hofs, u32 mm, u32 mf) {
    Shot *c = h->cur;
    if (!c || !c->geo) return;
    c->lines[y] = 1; c->screen[y] = (u8)screen; c->hofs[y] = (u16)hofs; c->mbm[y] = (u8)mm; c->mbf[y] = (u8)mf;
}

/* ---- threads --------------------------------------------------------------------------------- */
static void *pool_main(void *a) {
    Pool *p = a;
    pthread_mutex_lock(&p->mu);
    for (;;) {
        while (p->next >= p->jobs) pthread_cond_wait(&p->wake, &p->mu);
        int j = p->next++;
        pthread_mutex_unlock(&p->mu); p->fn(p->arg, j); pthread_mutex_lock(&p->mu);
        if (!--p->pending) pthread_cond_signal(&p->done);
    }
    return 0;
}
static void pool_run(Pool *p, int jobs, void (*fn)(void *, int), void *arg) {
    static int started;             /* there is one Hires in a process that draws */
    while (started < p->threads - 1) {
        pthread_t t;
        if (pthread_create(&t, 0, pool_main, p)) break;
        pthread_detach(t); started++;
    }
    pthread_mutex_lock(&p->mu);
    p->fn = fn; p->arg = arg; p->next = 0; p->pending = p->jobs = jobs;
    pthread_cond_broadcast(&p->wake);
    while (p->next < p->jobs) { int j = p->next++; pthread_mutex_unlock(&p->mu); fn(arg, j); pthread_mutex_lock(&p->mu); p->pending--; }
    while (p->pending) pthread_cond_wait(&p->done, &p->mu);
    p->jobs = p->next = 0;
    pthread_mutex_unlock(&p->mu);
}

/* ---- textures, decoded once and kept while their memory does not change ------------------------ */
#define PIX(r, g, b, a) ((u32)(r) | (u32)(g) << 6 | (u32)(b) << 12 | (u32)(a) << 18)
static inline u32 x6(u32 c) { return c ? c * 2 + 1 : 0; }
static inline u32 rgb6(u32 c) { return PIX(x6(c & 31), x6(c >> 5 & 31), x6(c >> 10 & 31), 0); }
static inline u16 rd16r(const u8 *p) { u16 v; memcpy(&v, p, 2); return v; }
static inline u32 rd32r(const u8 *p) { u32 v; memcpy(&v, p, 4); return v; }
static inline u32 depth24(u32 d) { d &= 0x7FFF; return d * 0x200 + ((d + 1) / 0x8000) * 0x1FF; }
static u32 mix15(u32 a, u32 b, u32 wa, u32 wb, u32 div) { u32 o = 0; for (int k = 0; k < 15; k += 5) o |= (((a >> k & 31) * wa + (b >> k & 31) * wb) / div) << k; return o; }

#define T8(a) (s->tex[(a) & (TEXSZ - 1)])
#define P16(a) rd16r(s->pal + ((a) & (PALSZ - 2)))
#define OPQ (31u << 18)
static u32 texel(const Shot *s, u32 fmt, u32 base, u32 pb, u32 sw, u32 x, u32 y, int trans0) {
    u32 i = y * sw + x, v;
    switch (fmt) {
    case 1: v = T8(base + i); return rgb6(P16(pb + (v & 31) * 2)) | ((v >> 5) * 4 + (v >> 6)) << 18;
    case 2: v = T8(base + (i >> 2)) >> ((i & 3) * 2) & 3; return !v && trans0 ? 0 : rgb6(P16(pb + v * 2)) | OPQ;
    case 3: v = T8(base + (i >> 1)) >> ((i & 1) * 4) & 15; return !v && trans0 ? 0 : rgb6(P16(pb + v * 2)) | OPQ;
    case 4: v = T8(base + i); return !v && trans0 ? 0 : rgb6(P16(pb + v * 2)) | OPQ;
    case 5: {
        u32 blk = (y >> 2) * (sw >> 2) + (x >> 2), tv = T8(base + blk * 4 + (y & 3)) >> ((x & 3) * 2) & 3, slot = base >> 17 & 3;
        u32 pi = 0x20000 + (slot & 2 ? 0x10000 : 0) + ((base & 0x1FFFF) >> 1) + blk * 2;
        pi = T8(pi) | (u32)T8(pi + 1) << 8;
        u32 pa = pb + (pi & 0x3FFF) * 4, mode = pi >> 14;
        if (mode & 1) {
            u32 c0 = P16(pa), c1 = P16(pa + 2);
            if (tv < 2) return rgb6(tv ? c1 : c0) | OPQ;
            if (mode == 1) return tv == 3 ? 0 : rgb6(mix15(c0, c1, 1, 1, 2)) | OPQ;
            return rgb6(tv == 2 ? mix15(c0, c1, 5, 3, 8) : mix15(c0, c1, 3, 5, 8)) | OPQ;
        }
        return !mode && tv == 3 ? 0 : rgb6(P16(pa + tv * 2)) | OPQ;
    }
    case 6: v = T8(base + i); return rgb6(P16(pb + (v & 7) * 2)) | (v >> 3) << 18;
    default: v = T8(base + i * 2) | (u32)T8(base + i * 2 + 1) << 8; return rgb6(v) | (v & 0x8000 ? OPQ : 0);
    }
}

static u32 sum_pages(const u32 *ver, u32 n, u32 off, u32 len, u32 h) {
    if (!len) return h;
    for (u32 p = off / PAGE, e = (off + len - 1) / PAGE; p <= e; p++) h = (h ^ ver[p % n]) * 16777619u;
    return h;
}

static const Tex *texture(Hires *h, const Shot *s, u32 tex, u32 pltt) {
    u32 fmt = tex >> 26 & 7, lw = 3 + (tex >> 20 & 7), lh = 3 + (tex >> 23 & 7), sw = 1u << lw, sh = 1u << lh, base = (tex & 0xFFFF) * 8;
    u32 pb = pltt * (fmt == 2 ? 8 : 16);
    static const u8 bpp[8] = {0, 8, 2, 4, 8, 2, 8, 16};
    static const u16 pn[8] = {0, 64, 8, 32, 512, 0, 16, 0};
    int fx = (tex >> 16 & 1) && (tex >> 18 & 1), fy = (tex >> 17 & 1) && (tex >> 19 & 1);
    u32 key[3] = {(tex & 0x3FF0FFFF) | (u32)fx << 30 | (u32)fy << 31, pltt, 1};
    u32 len = sw * sh * bpp[fmt] / 8, sum = sum_pages(s->texver, TEXPG, base, len, 2166136261u), psum;
    u32 list = 0x20000 + (base >> 18 & 1 ? 0x10000 : 0) + ((base & 0x1FFFF) >> 1), span = pn[fmt];       /* list: a compressed texture's palette for each 4x4 block */
    if (fmt == 5) sum = sum_pages(s->texver, TEXPG, list, len / 2, sum);
    u32 at = (key[0] * 2654435761u ^ key[1] * 40503u) >> 22;
    Tex *t = 0, *old = 0;
    for (u32 i = 0; i < 8; i++) {
        Tex *k = &h->t[(at + i) % NTEX];
        if (k->px && !memcmp(k->key, key, sizeof key)) { t = k; break; }
        if (!old || !k->px || (old->px && k->used < old->used)) old = k;
    }
    if (t && t->sum == sum && t->psum == sum_pages(s->palver, PALPG, pb, t->span, 1)) { t->used = h->tick; return t; }
    if (fmt == 5) for (u32 k = 0; k < len / 2; k += 2) { u32 end = ((T8(list + k) | (u32)T8(list + k + 1) << 8) & 0x3FFF) * 4 + 8; if (end > span) span = end; }      /* only what it uses: others' colours move */
    psum = sum_pages(s->palver, PALPG, pb, span < PALSZ ? span : PALSZ, 1);
    if (!t) t = old;
    if (t->px && t->used == h->tick && memcmp(t->key, key, sizeof key)) return 0;       /* eight textures of one frame in one spot: this one goes without */
    u32 dw = sw << fx, dh = sh << fy, bytes = dw * dh * 4;
    if (t->bytes != bytes) {
        free(t->px); h->tex_bytes -= t->bytes; t->bytes = 0;
        t->px = malloc(bytes);
        if (!t->px) return 0;
        t->bytes = bytes; h->tex_bytes += bytes;
    }
    if (memcmp(t->key, key, sizeof key)) t->place = 0;
    memcpy(t->key, key, sizeof key);
    t->stale = 1; t->psum = psum; t->span = span < PALSZ ? span : PALSZ; t->sum = sum; t->used = h->tick; t->sw = (int)lw + fx; t->sh = (int)lh + fy;
    int tr = tex >> 29 & 1;
    for (u32 y = 0; y < sh; y++) {
        u32 *d = t->px + y * dw;
        for (u32 x = 0; x < sw; x++) d[x] = texel(s, fmt, base, pb, sw, x, y, tr);
        if (fx) for (u32 x = 0; x < sw; x++) d[sw + x] = d[sw - 1 - x];
        if (fy) memcpy(t->px + (dh - 1 - y) * dw, d, dw * 4);
    }
    return t;
}
/* the texture's place on the graphics chip's sheet, for a vertex; mirroring is left to the shader */
static u32 placed(Hires *h, const Shot *s, u32 tex, u32 pltt) {
    Tex *t = (Tex *)texture(h, s, tex & ~0xF0000u, pltt);
    if (!t) { h->loose = 1; return 0; }
    if (t->sheet != h->sheet) { t->place = 0; t->sheet = h->sheet; }
    if (!t->place || t->stale) { t->place = gl_texture(h->gl, t->px, 1 << t->sw, 1 << t->sh, t->place); t->stale = 0; }
    if (!t->place) h->loose = 1;
    return t->place;
}
static void trim(Hires *h) {
    if (h->tex_bytes <= TEX_BUDGET) return;
    for (int i = 0; i < NTEX; i++) if (h->t[i].px && h->t[i].used + 30 < h->tick) { free(h->t[i].px); h->tex_bytes -= h->t[i].bytes; memset(&h->t[i], 0, sizeof h->t[i]); }
}

/* ---- following polygons from one list to the next ---------------------------------------------- */
typedef struct { float x, y, w; } Mid;
static Mid middle(const HPoly *p) { Mid m = {0, 0, 0}; for (int i = 0; i < p->n; i++) { m.x += (float)p->v[i].x; m.y += (float)p->v[i].y; m.w += (float)p->v[i].w; } float k = 1.0f / p->n; m.x *= k; m.y *= k; m.w *= k; return m; }

static void match(Hires *h, const Geo *a, const Geo *b) {
    if (h->ma == a->seq && h->mb == b->seq) return;
    h->ma = a->seq; h->mb = b->seq; h->msum = h->mall = 0;
    static s16 head[4096], next[HPOLYS];        /* the drawing thread only */
    static Mid mid[HPOLYS];
    static u8 taken[HPOLYS];
    memset(head, -1, sizeof head); memset(taken, 0, b->n);
    for (int i = (int)b->n - 1; i >= 0; i--) { u32 k = b->p[i].id >> 20; next[i] = head[k]; head[k] = (s16)i; mid[i] = middle(&b->p[i]); }
    for (u32 i = 0; i < a->n; i++) {
        const HPoly *p = &a->p[i];
        h->match[i] = -1;
        if (!p->shown) continue;
        h->mall++;
        Mid m = middle(p);
        float best = 0.5f; int bi = -1, tried = 0;      /* half the way from the middle to the edge of the screen is no movement but another thing */
        for (int j = head[p->id >> 20]; j >= 0 && tried < 160; j = next[j]) {
            const HPoly *q = &b->p[j];
            if (taken[j] || q->id != p->id || q->n != p->n || q->view != p->view) continue;
            tried++;
            float w = (fabsf(m.w) + fabsf(mid[j].w)) * 0.5f + 1.0f;
            float d = (fabsf(m.x - mid[j].x) + fabsf(m.y - mid[j].y) + fabsf(m.w - mid[j].w)) / w;
            if (q->tex != p->tex || q->pltt != p->pltt) d += 0.05f;
            if (d < best) { best = d; bi = j; if (d < 1e-4f) break; }
        }
        if (bi >= 0) { taken[bi] = 1; h->match[i] = (s16)bi; h->msum++; }
    }
    if (h->msum * 5 < h->mall * 2) { for (u32 i = 0; i < a->n; i++) h->match[i] = -1; }     /* another scene */
    atomic_store(&h->pct, h->mall ? h->msum * 100 / h->mall : 0);
}

/* ---- polygons to the enlarged screen ------------------------------------------------------------ */
typedef struct { float x, y, z, w, s, t, r, g, b; } CV;
static CV mixv(const CV *a, const CV *b, float f) {
    const float *p = (const float *)a, *q = (const float *)b; CV o; float *d = (float *)&o;
    for (int i = 0; i < 9; i++) d[i] = p[i] + (q[i] - p[i]) * f;
    return o;
}
static int clip(CV *v, int n) {
    CV o[48];
    for (int k = 0; k < 6 && n; k++) {
        int m = 0;
        float sg = k & 1 ? -1.0f : 1.0f;
        for (int i = 0; i < n; i++) {
            const CV *a = &v[i], *b = &v[(i + 1) % n];
            float ca = k < 2 ? a->x : k < 4 ? a->y : a->z, cb = k < 2 ? b->x : k < 4 ? b->y : b->z;
            float da = a->w - sg * ca, db = b->w - sg * cb;
            if (da >= 0) o[m++] = *a;
            if ((da >= 0) != (db >= 0)) o[m++] = mixv(a, b, da / (da - db));
        }
        memcpy(v, o, sizeof *v * (size_t)m); n = m;
    }
    return n;
}

static RP *new_rp(Hires *h) {
    if (h->nrp == h->crp) {
        u32 c = h->crp ? h->crp * 2 : 4096;
        RP *p = realloc(h->rp, sizeof *p * c);
        if (!p) return 0;
        h->rp = p; h->crp = c;
    }
    return &h->rp[h->nrp++];
}
static void rows_of(RP *p) {
    float lo = 1e9f, hi = -1e9f;
    for (int i = 0; i < p->n; i++) { if (p->v[i].y < lo) lo = p->v[i].y; if (p->v[i].y > hi) hi = p->v[i].y; }
    p->y0 = (int)ceilf(lo - 0.5f); p->y1 = (int)ceilf(hi - 0.5f);
}
/* a line as thick as a DS pixel */
static void thick(RP *p, RV a, RV b, float n) {
    RV c = b, d = a;
    if (fabsf(a.x - b.x) >= fabsf(a.y - b.y)) { if (fabsf(a.x - b.x) < n) { if (a.x < b.x) b.x = c.x = a.x + n; else a.x = d.x = b.x + n; } c.y += n; d.y += n; }
    else { if (fabsf(a.y - b.y) < n) { if (a.y < b.y) b.y = c.y = a.y + n; else a.y = d.y = b.y + n; } c.x += n; d.x += n; }
    p->v[0] = a; p->v[1] = b; p->v[2] = c; p->v[3] = d; p->n = 4;
    rows_of(p);
}

static int late(u32 attr, u32 tex, u32 disp) {      /* gpu3d_render.c's late_pass */
    u32 a = attr >> 16 & 31, mode = attr >> 4 & 3, fmt = tex >> 26 & 7;
    if (a && a < 31) return 1;
    if (!(disp & 1) || (fmt != 1 && fmt != 6)) return 0;
    return mode != 1 && !(mode == 3 && !(attr >> 24 & 63));
}
static int cmp_u64(const void *a, const void *b) { u64 x = *(const u64 *)a, y = *(const u64 *)b; return (x > y) - (x < y); }

/* Many small pictures often share a texture, and smoothing must not mix in the one beside. An upright rectangle of a texture is
 * taken for such a picture and keeps to its own texels, except where it ends with the texture and that repeats: a tile. */
static void box(const HPoly *p, u32 *o) {
    o[0] = o[1] = 0x7FFF8000u;
    s32 lo[2] = {1 << 30, 1 << 30}, hi[2] = {-(1 << 30), -(1 << 30)};
    for (int k = 0; k < p->n; k++) for (int a = 0; a < 2; a++) { s32 c = a ? p->v[k].t : p->v[k].s; if (c < lo[a]) lo[a] = c; if (c > hi[a]) hi[a] = c; }
    for (int k = 0; k < p->n; k++) if ((p->v[k].s != lo[0] && p->v[k].s != hi[0]) || (p->v[k].t != lo[1] && p->v[k].t != hi[1])) return;
    for (int a = 0; a < 2; a++) {
        s32 size = 128 << (p->tex >> (a ? 23 : 20) & 7), first = lo[a] >> 4, last = ((hi[a] + 15) >> 4) - 1; int repeats = p->tex >> (16 + a) & 1;
        if (repeats && !(lo[a] & (size - 1))) first = -32768;
        if (repeats && !(hi[a] & (size - 1))) last = 32767;
        if (last < first) last = first;
        o[a] = ((u32)first & 0xFFFF) | (u32)last << 16;
    }
}

static void prepare(Hires *h, const Shot *s, const Geo *a, const Geo *b, float t, int n, int gpu) {
    h->nrp = 0;
    if (gpu) { h->sheet = gl_sheet(h->gl); h->loose = 0; }
    u32 no = 0;
    int wbuf = a->swap >> 1 & 1;
    for (u32 i = 0; i < a->n; i++) {
        const HPoly *p = &a->p[i];
        if (!p->shown) continue;
        const HPoly *q = b && h->match[i] >= 0 ? &b->p[h->match[i]] : 0;
        CV v[48];
        int m = p->n;
        for (int k = 0; k < m; k++) {
            const HiVertex *c = &p->v[k];
            v[k] = (CV){(float)c->x, (float)c->y, (float)c->z, (float)c->w, (float)c->s, (float)c->t, c->r, c->g, c->b};
            if (!q) continue;
            const HiVertex *d = &q->v[k];
            CV e = {(float)d->x, (float)d->y, (float)d->z, (float)d->w, (float)d->s, (float)d->t, d->r, d->g, d->b};
            if (abs(d->s - c->s) > 128 || abs(d->t - c->t) > 128) { e.s = v[k].s; e.t = v[k].t; }     /* a scroll that wrapped, not a movement */
            v[k] = mixv(&v[k], &e, t);
        }
        m = clip(v, m);
        if (!m || m > 10) continue;
        RP r;
        memset(&r, 0, sizeof r);
        u32 attr = p->attr;
        r.attr = attr; r.alpha = attr >> 16 & 31; r.id = attr >> 24 & 63; r.mode = attr >> 4 & 3; r.wire = !r.alpha;
        r.mask = r.mode == 3 && !r.id; r.wbuf = wbuf;
        r.edge = (s->disp3d >> 5 & 1) && (r.alpha == 31 || r.wire);
        if ((s->disp3d & 1) && (p->tex >> 26 & 7) && gpu) { static const u32 some; r.tex = &some; r.rtex = p->tex; r.rpltt = (p->pltt & 0x1FFF) | placed(h, s, p->tex, p->pltt) << 13; box(p, r.box); }
        else if ((s->disp3d & 1) && (p->tex >> 26 & 7)) {
            const Tex *x = texture(h, s, p->tex, p->pltt);
            if (!x) continue;
            r.tex = x->px; r.shift = x->sw; r.ms = (1 << x->sw) - 1; r.mt = (1 << x->sh) - 1;
            r.cs = !(p->tex >> 16 & 1); r.ct = !(p->tex >> 17 & 1);
        }
        float x1 = (float)(p->view & 255), y1 = (float)(p->view >> 8 & 255), vw = (float)((p->view >> 16 & 255) + 1) - x1, vh = (float)((p->view >> 24) + 1) - y1;
        float lo = 1e9f, hi = -1e9f, area = 0, len = 0, w0 = v[0].w;
        for (int k = 0; k < m; k++) {
            const CV *c = &v[k];
            float w = c->w > 1 ? c->w : 1, iw = 1.0f / w;
            RV *o = &r.v[k];
            o->x = ((c->x * iw + 1) * 0.5f * vw + x1) * (float)n;
            float y = 192 - ((c->y * iw + 1) * 0.5f * vh + y1);
            o->y = y * (float)n;
            if (y < lo) lo = y;
            if (y > hi) hi = y;
            float z = (c->z * iw * 16384 + 16383) * 512;
            o->z = z < 0 ? 0 : z > 16777215.0f ? 16777215.0f : z;
            if (fabsf(w - w0) > w0 * 1e-5f) r.persp = 1;
            o->iw = iw; o->r = c->r * iw; o->g = c->g * iw; o->b = c->b * iw; o->s = c->s * iw * 0.0625f; o->t = c->t * iw * 0.0625f;
        }
        r.n = m;
        int fa = 0, fb = 0;
        for (int k = 0; k < m; k++) {
            const RV *c = &r.v[k], *d = &r.v[(k + 1) % m];
            area += c->x * d->y - d->x * c->y;
            for (int j = k + 1; j < m; j++) { float l = fabsf(c->x - r.v[j].x) + fabsf(c->y - r.v[j].y); if (l > len) { len = l; fa = k; fb = j; } }
        }
        u32 first = h->nrp;
        if (r.wire) {
            for (int k = 0; k < m; k++) { RP *o = new_rp(h); if (!o) return; *o = r; thick(o, r.v[k], r.v[(k + 1) % m], (float)n); }
        } else {
            RP *o = new_rp(h);
            if (!o) return;
            *o = r;
            if (fabsf(area) < 0.02f * (len + 0.01f)) thick(o, r.v[fa], r.v[fb], (float)n); else rows_of(o);     /* no area: a line or a dot, drawn all the same */
        }
        int l = late(attr, p->tex, s->disp3d);
        s32 top = (s32)floorf(lo), bot = (s32)floorf(hi);
        for (u32 k = first; k < h->nrp; k++) {
            if (no == h->corder) { u32 c = h->corder ? h->corder * 2 : 4096; u64 *x = realloc(h->order, c * sizeof *x); if (!x) return; h->order = x; h->corder = c; }
            h->order[no++] = k | (l ? (u64)1 << 63 | (a->swap & 1 ? 0 : (u64)(bot + 512) << 40 | (u64)(top + 512) << 24) : 0);
        }
    }
    qsort(h->order, no, sizeof *h->order, cmp_u64);
    h->nrp = no;
}

/* ---- drawing -------------------------------------------------------------------------------------- */
enum { A_TRANS = 1 << 12, A_FOG = 1 << 13, A_EDGE = 1 << 14, A_STENCIL = 1 << 15 };

typedef struct {
    Hires *h; const Shot *s; int n, w, hh; u32 toon[32]; int bands;
    int m, soften;              /* the picture's scale, a multiple of n */
    int gpu, textures;
} Job;

static inline u32 sample(const RP *P, float s, float t) {
    s32 x = (s32)floorf(s), y = (s32)floorf(t);
    if (P->cs) x = x < 0 ? 0 : x > P->ms ? P->ms : x; else x &= P->ms;
    if (P->ct) y = y < 0 ? 0 : y > P->mt ? P->mt : y; else y &= P->mt;
    return P->tex[(y << P->shift) | x];
}
static inline u32 modulate(u32 t, u32 r, u32 g, u32 b) {
    return PIX((((t & 63) + 1) * (r + 1) - 1) >> 6, (((t >> 6 & 63) + 1) * (g + 1) - 1) >> 6, (((t >> 12 & 63) + 1) * (b + 1) - 1) >> 6, 0);
}

/* any polygon: gpu3d_render.c's fragment, shade and translucent */
static void slow_pixel(const Job *J, const RP *P, u32 i, float d, u32 r, u32 g, u32 b, float s, float t) {
    Hires *h = J->h;
    const Shot *S = J->s;
    u32 disp = S->disp3d, pa = h->pattr[i];
    if (P->mask) { h->pattr[i] = pa | A_STENCIL; return; }
    u32 a = P->wire ? 31 : P->alpha;
    if (P->mode == 2) { u32 c = J->toon[r >> 1]; r = c & 63; g = c >> 6 & 63; b = c >> 12 & 63; }
    if (P->tex) {
        u32 T = sample(P, s, t), ta = T >> 18 & 31, tr = T & 63, tg = T >> 6 & 63, tb = T >> 12 & 63;
        if (!ta && P->mode != 1) return;
        if (P->mode == 1) {
            u32 a6 = x6(ta);
            if (ta == 31) { r = tr; g = tg; b = tb; }
            else if (ta) { r = (tr * a6 + r * (63 - a6)) / 64; g = (tg * a6 + g * (63 - a6)) / 64; b = (tb * a6 + b * (63 - a6)) / 64; }
        } else {
            u32 c = modulate(T, r, g, b), nr = c & 63, ng = c >> 6 & 63, nb = c >> 12 & 63;
            if (P->mode == 2 && (disp & 2)) { nr = nr + r > 63 ? 63 : nr + r; ng = ng + g > 63 ? 63 : ng + g; nb = nb + b > 63 ? 63 : nb + b; }
            r = nr; g = ng; b = nb;
            a = (((x6(ta) + 1) * (x6(a) + 1) - 1) / 64) >> 1;
        }
    }
    if ((disp & 4) ? a <= (u32)(S->regs[0x40] & 31) : !a) return;
    if (P->mode == 3 && P->id) {
        if (pa & A_STENCIL) { h->pattr[i] = pa & ~(u32)A_STENCIL; return; }
        if ((pa & 63) == P->id) return;
    }
    if (a < 31) {
        if ((pa & A_TRANS) && (pa >> 6 & 63) == P->id) return;
        u32 old = h->color[i], oa = old >> 18 & 31;
        if ((disp & 8) && oa) {
            r = (r * (a + 1) + (old & 63) * (31 - a)) >> 5; g = (g * (a + 1) + (old >> 6 & 63) * (31 - a)) >> 5; b = (b * (a + 1) + (old >> 12 & 63) * (31 - a)) >> 5;
            if (oa > a) a = oa;
        }
        h->color[i] = PIX(r, g, b, a);
        if (P->attr & (1u << 11)) h->depth[i] = d;
        u32 na = (pa & (63 | A_EDGE | A_STENCIL)) | P->id << 6 | A_TRANS;
        if ((pa & A_FOG) && (P->attr & (1u << 15))) na |= A_FOG;
        h->pattr[i] = na;
        return;
    }
    h->color[i] = PIX(r, g, b, 31); h->depth[i] = d;
    h->pattr[i] = (pa & A_STENCIL) | P->id | (P->attr & (1u << 15) ? A_FOG : 0) | (P->edge ? A_EDGE : 0);
}

static void polygon_rows(const Job *J, const RP *P, int ylo, int yhi) {
    Hires *h = J->h;
    const Shot *S = J->s;
    int y0 = P->y0 < ylo ? ylo : P->y0, y1 = P->y1 > yhi ? yhi : P->y1, equal = P->attr >> 14 & 1;
    /* most of a scene: opaque or cut-out, plainly lit */
    int plain = P->mode == 0 && P->alpha == 31 && !equal;
    u32 ref = S->disp3d & 4 ? S->regs[0x40] & 31 : 0, na = P->id | (P->attr & (1u << 15) ? A_FOG : 0) | (P->edge ? A_EDGE : 0);
    for (int y = y0; y < y1; y++) {
        float yc = (float)y + 0.5f;
        RV l = {0}, r = {0};
        int k = 0;
        for (int i = 0; i < P->n; i++) {
            const RV *a = &P->v[i], *b = &P->v[i + 1 == P->n ? 0 : i + 1];
            if (a->y > b->y) { const RV *x = a; a = b; b = x; }
            if (!(a->y <= yc && yc < b->y)) continue;
            float f = (yc - a->y) / (b->y - a->y);
            RV c;
            const float *p = (const float *)a, *q = (const float *)b; float *o = (float *)&c;
            for (int j = 0; j < 9; j++) o[j] = p[j] + (q[j] - p[j]) * f;
            if (!k++) l = r = c; else if (c.x < l.x) l = c; else if (c.x > r.x) r = c;
        }
        if (k < 2) continue;
        int x0 = (int)ceilf(l.x - 0.5f), x1 = (int)ceilf(r.x - 0.5f);
        if (x0 < 0) x0 = 0;
        if (x1 > J->w) x1 = J->w;
        if (x0 >= x1) continue;
        float inv = 1.0f / (r.x - l.x), f0 = ((float)x0 + 0.5f - l.x) * inv;
        float dz = (r.z - l.z) * inv, z = l.z + (r.z - l.z) * f0, dq = (r.iw - l.iw) * inv, q = l.iw + (r.iw - l.iw) * f0;
        float dr = (r.r - l.r) * inv, cr = l.r + (r.r - l.r) * f0, dg = (r.g - l.g) * inv, cg = l.g + (r.g - l.g) * f0, db = (r.b - l.b) * inv, cb = l.b + (r.b - l.b) * f0;
        float ds = (r.s - l.s) * inv, cs = l.s + (r.s - l.s) * f0, dt = (r.t - l.t) * inv, ct = l.t + (r.t - l.t) * f0;
        float w = 1.0f / q;
        u32 row = (u32)(y * J->w);
        float *depth = h->depth + row;
        for (int x = x0; x < x1; x++, z += dz, q += dq, cr += dr, cg += dg, cb += db, cs += ds, ct += dt) {
            if (P->persp) w = 1.0f / q;
            float d = P->wbuf ? w : z, old = depth[x];
            if (equal ? !(d + 512.0f >= old && d <= old + 512.0f) : !(d < old)) continue;
            u32 vr = (u32)(cr * w + 0.004f), vg = (u32)(cg * w + 0.004f), vb = (u32)(cb * w + 0.004f);     /* a corner's whole colour must not fall short by rounding */
            vr = vr > 63 ? 63 : vr; vg = vg > 63 ? 63 : vg; vb = vb > 63 ? 63 : vb;
            u32 i = row + (u32)x;
            if (plain) {
                u32 c = PIX(vr, vg, vb, 0);
                if (P->tex) {
                    u32 T = sample(P, cs * w, ct * w), ta = T >> 18;
                    if (!ta) continue;
                    if (ta < 31) { slow_pixel(J, P, i, d, vr, vg, vb, cs * w, ct * w); continue; }
                    c = modulate(T, vr, vg, vb);
                }
                if ((S->disp3d & 4) && ref >= 31) continue;
                h->color[i] = c | OPQ; depth[x] = d; h->pattr[i] = (h->pattr[i] & A_STENCIL) | na;
            } else {
                slow_pixel(J, P, i, d, vr, vg, vb, cs * w, ct * w);
            }
        }
    }
}

static void rear(const Job *J, int y0, int y1) {
    Hires *h = J->h;
    const Shot *S = J->s;
    u32 cc = rd32r(S->regs + 0x50), id = cc >> 24 & 63;
    if (S->disp3d & 0x4000) {
        u32 off = rd16r(S->regs + 0x56), xo = off & 255, yo = off >> 8 & 255;
        for (int y = y0; y < y1; y++)
            for (int x = 0; x < J->w; x++) {
                u32 a = ((((u32)(y / J->n) + yo) & 255) * 256 + (((u32)(x / J->n) + xo) & 255)) * 2, i = (u32)(y * J->w + x);
                u32 c = rd16r(S->tex + 0x40000 + a), d = rd16r(S->tex + 0x60000 + a);
                h->color[i] = rgb6(c) | (c & 0x8000 ? OPQ : 0); h->depth[i] = (float)depth24(d); h->pattr[i] = id | (d & 0x8000 ? A_FOG : 0);
            }
        return;
    }
    u32 c = rgb6(cc) | (cc >> 16 & 31) << 18, pa = id | (cc & 0x8000 ? A_FOG : 0);
    float d = (float)depth24(rd16r(S->regs + 0x54));
    for (int i = y0 * J->w; i < y1 * J->w; i++) { h->color[i] = c; h->depth[i] = d; h->pattr[i] = pa; }
}

#define BANDS 24
static void band_draw(void *a, int k) {
    const Job *J = a;
    Hires *h = J->h;
    int y0 = J->hh * k / BANDS, y1 = J->hh * (k + 1) / BANDS;
    rear(J, y0, y1);
    for (u32 i = 0; i < h->nrp; i++) {
        const RP *P = &h->rp[h->order[i] & 0xFFFFFF];
        if (P->y1 > y0 && P->y0 < y1) polygon_rows(J, P, y0, y1);
    }
}

/* edge marking and fog, on one row: they change only colours, and read nothing but depths and IDs of others */
static void finish_row(const Job *J, int y) {
    Hires *h = J->h;
    const Shot *S = J->s;
    const u8 *RG = S->regs;
    if (S->disp3d & 0x20) {
        u32 rid = rd32r(RG + 0x50) >> 24 & 63, ea = S->disp3d & 0x10 ? 16 : 31;
        float rd = (float)depth24(rd16r(RG + 0x54));
        int e = (J->n + 1) / 2;         /* half the DS's line on each picture, so lines get finer but not too thin */
        for (int x = 0; x < J->w; x++) {
            u32 i = (u32)(y * J->w + x), pa = h->pattr[i];
            if (!(pa & A_EDGE)) continue;
            u32 id = pa & 63; float d = h->depth[i]; int mark = 0;
            for (int k = 0; k < 4 && !mark; k++) {
                int nx = x + (k == 0 ? e : k == 1 ? -e : 0), ny = y + (k == 2 ? e : k == 3 ? -e : 0);
                if (nx < 0 || nx >= J->w || ny < 0 || ny >= J->hh) mark = rid != id && d < rd;
                else { u32 j = (u32)(ny * J->w + nx); mark = (h->pattr[j] & 63) != id && d < h->depth[j]; }
            }
            if (mark) h->color[i] = rgb6(rd16r(RG + 0x30 + 2 * (id >> 3))) | ea << 18;
        }
    }
    if (S->disp3d & 0x80) {
        u32 fc = rd32r(RG + 0x58), off = rd16r(RG + 0x5C) & 0x7FFF, step = 0x400 >> (S->disp3d >> 8 & 15), col = rgb6(fc), fa = fc >> 16 & 31;
        for (int x = 0; x < J->w; x++) {
            u32 i = (u32)(y * J->w + x);
            if (!(h->pattr[i] & A_FOG)) continue;
            float df = h->depth[i];
            u32 d = (u32)(df > 16777215.0f ? 16777215.0f : df) >> 9, dens, first = off + step;
            if (d < first) dens = RG[0x60] & 127;
            else if (d >= off + step * 32 || !step) dens = RG[0x7F] & 127;
            else { u32 n = (d - off) / step - 1, f = (d - off) % step; dens = ((RG[0x60 + n] & 127) * (step - f) + (RG[0x61 + n] & 127) * f) / step; }
            if (dens >= 127) dens = 128;
            u32 c = h->color[i], a = ((d < first ? 31 : fa) * dens + (c >> 18 & 31) * (128 - dens)) / 128, o = 128 - dens;
            if (!(S->disp3d & 0x40)) c = PIX(((col & 63) * dens + (c & 63) * o) / 128, ((col >> 6 & 63) * dens + (c >> 6 & 63) * o) / 128, ((col >> 12 & 63) * dens + (c >> 12 & 63) * o) / 128, 0);
            h->color[i] = (c & 0x3FFFF) | a << 18;
        }
    }
}

/* ---- the picture ------------------------------------------------------------------------------------ */
static inline u32 rgb888(u32 c) { u32 r = c & 31, g = c >> 5 & 31, b = c >> 10 & 31; return 0xFF000000u | (r << 3 | r >> 2) << 16 | (g << 3 | g >> 2) << 8 | (b << 3 | b >> 2); }
static inline u32 from6(u32 c) { u32 r = c & 63, g = c >> 6 & 63, b = c >> 12 & 63; return 0xFF000000u | (r << 2 | r >> 4) << 16 | (g << 2 | g >> 4) << 8 | (b << 2 | b >> 4); }
static inline u32 bright(u32 c, u32 mode, u32 f) {
    if (mode != 1 && mode != 2) return c;
    u32 o = 0xFF000000u;
    for (int k = 0; k < 24; k += 8) { u32 v = c >> k & 255; v = mode == 1 ? v + ((255 - v) * f >> 4) : v - (v * f >> 4); o |= v << k; }
    return o;
}
static inline u32 blend(u32 a, u32 b, u32 ea, u32 eb) {
    u32 o = 0xFF000000u;
    for (int k = 0; k < 24; k += 8) { u32 v = ((a >> k & 255) * ea + (b >> k & 255) * eb) >> 4; o |= (v > 255 ? 255 : v) << k; }
    return o;
}
static inline u32 with3d(u32 p, u32 kind, u32 other, u32 ea, u32 eb) {
    u32 c = from6(p), a = p >> 18 & 31;
    switch (kind) {
    case HK_ALPHA: return a < 31 ? blend(c, other, a / 2, 16 - a / 2) : c;
    case HK_UP: return bright(c, 1, ea);
    case HK_DOWN: return bright(c, 2, ea);
    case HK_BEHIND: return blend(other, c, ea, eb);
    case HK_OVER: return other;
    default: return c;
    }
}

typedef struct { const Job *J; int screen; int three; } Screen;

static void band_finish(void *a, int k) {
    const Job *J = a;
    for (int y = J->hh * k / BANDS; y < J->hh * (k + 1) / BANDS; y++) finish_row(J, y);
}
static void band_compose(void *a, int k) {
    const Screen *C = a;
    const Job *J = C->J;
    Hires *h = J->h;
    const Shot *S = J->s;
    int n = J->n, m = J->m, q = m / n, i0 = C->screen;
    for (int y = H * k / BANDS; y < H * (k + 1) / BANDS; y++) {
        int hi = S->lines[y] && S->screen[y] == i0;
        u32 base[W];
        for (int x = 0; x < W; x++) base[x] = hi ? bright(rgb888(S->without[y * W + x]), S->mbm[y], S->mbf[y]) : S->fb[i0][y * W + x];
        for (int j = 0; j < m; j++) {
            u32 *d = h->out[i0] + (size_t)(y * m + j) * (size_t)(W * m);
            if (J->soften) { const u32 *so = h->soft[i0] + (y * m + j) * 4 / m * (W * 4); for (int x = 0; x < W * m; x++) d[x] = so[x * 4 / m]; }
            else if (j) { memcpy(d, d - W * m, (size_t)(W * m) * 4); }
            else for (int x = 0; x < W; x++) for (int i = 0; i < m; i++) d[x * m + i] = base[x];
        }
        if (!hi) continue;
        for (int j = 0; j < m; j++) {
            u32 *d = h->out[i0] + (size_t)(y * m + j) * (size_t)(W * m);
            const u32 *c = h->color + (size_t)(y * n + j / q) * (size_t)(W * n);
            for (int x = 0; x < W; x++) {
                u32 at = (u32)(y * W + x), kind = S->kind[at], sx = ((u32)x + S->hofs[y]) & 511;
                if (kind == HK_FINAL || sx >= W) continue;
                u32 other = rgb888(S->other[at]);
                for (int i = 0; i < m; i++) {
                    u32 p = c[sx * (u32)n + (u32)(i / q)];
                    if (p >> 18 & 31) d[x * m + i] = bright(with3d(p, kind, other, S->ea[at], S->eb[at]), S->mbm[y], S->mbf[y]);
                }
            }
        }
    }
}

/* Scale2x: a corner takes its neighbours' colour where two of them agree */
static void scale2x(const u32 *s, int w, int hh, u32 *d) {
    for (int y = 0; y < hh; y++) {
        const u32 *c = s + y * w, *u = y ? c - w : c, *b = y + 1 < hh ? c + w : c;
        u32 *o = d + y * 2 * (w * 2), *o2 = o + w * 2;
        for (int x = 0; x < w; x++) {
            u32 E = c[x], B = u[x], Hh = b[x], D = x ? c[x - 1] : E, F = x + 1 < w ? c[x + 1] : E;
            int on = B != Hh && D != F;
            o[2 * x] = on && D == B ? D : E; o[2 * x + 1] = on && B == F ? F : E;
            o2[2 * x] = on && D == Hh ? D : E; o2[2 * x + 1] = on && Hh == F ? F : E;
        }
    }
}
static void soften(Hires *h, const Shot *S, int i) {
    static u32 base[W * H];
    for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) {
        u32 at = (u32)(y * W + x);
        base[at] = S->lines[y] && S->screen[y] == i ? bright(rgb888(S->without[at]), S->mbm[y], S->mbf[y]) : S->fb[i][at];
    }
    scale2x(base, W, H, h->half);
    scale2x(h->half, W * 2, H * 2, h->soft[i]);
}

/* ---- for the graphics chip ---- */
static GlVertex *room(Hires *h, u32 n) {        /* for n in all */
    if (n > h->cgv) { u32 c = n + n / 2 + 4096; GlVertex *p = realloc(h->gv, c * sizeof *p); if (!p) return 0; h->gv = p; h->cgv = c; }
    return h->gv;
}
static void values(const RV *c, float *o) { o[0] = c->z; o[1] = c->iw; o[2] = c->r; o[3] = c->g; o[4] = c->b; o[5] = c->s; o[6] = c->t; o[7] = c->x; }
/* Do the corners' values lie in one plane over the screen? Then triangles give what rows would. */
static int flat(const RP *P) {
    const RV *v = P->v;
    int i = 1, j = 2; float best = 0;
    for (int p = 1; p < P->n; p++) for (int q = p + 1; q < P->n; q++) {
        float d = fabsf((v[p].x - v[0].x) * (v[q].y - v[0].y) - (v[q].x - v[0].x) * (v[p].y - v[0].y));
        if (d > best) { best = d; i = p; j = q; }
    }
    if (best < 1e-3f) return 1;
    float e1x = v[i].x - v[0].x, e1y = v[i].y - v[0].y, e2x = v[j].x - v[0].x, e2y = v[j].y - v[0].y, inv = 1.0f / (e1x * e2y - e2x * e1y), a[8], b[8], c[8], d[8];
    values(&v[0], a); values(&v[i], b); values(&v[j], c);
    for (int k = 1; k < P->n; k++) {
        if (k == i || k == j) continue;
        float x = v[k].x - v[0].x, y = v[k].y - v[0].y, f = (x * e2y - e2x * y) * inv, g = (e1x * y - x * e1y) * inv;
        values(&v[k], d);
        for (int m = 0; m < 7; m++) { float want = a[m] + (b[m] - a[m]) * f + (c[m] - a[m]) * g, big = fabsf(a[m]) + fabsf(b[m]) + fabsf(c[m]) + fabsf(d[m]); if (fabsf(d[m] - want) > big * 0.0008f) return 0; }
    }
    return 1;
}
static u32 rows(const RP *P, GlVertex base, GlVertex *o) {
    float y[10]; int n = P->n; u32 m = 0;
    for (int i = 0; i < n; i++) { int k = i; float c = P->v[i].y; while (k && y[k - 1] > c) { y[k] = y[k - 1]; k--; } y[k] = c; }
    for (int i = 0; i + 1 < n; i++) {
        float a = y[i], b = y[i + 1], mid = (a + b) * 0.5f, side[2][2][8]; int found = 0;       /* side: left, right; at a, at b */
        if (!(b > a)) continue;
        for (int k = 0; k < n && found < 2; k++) {
            const RV *p = &P->v[k], *q = &P->v[k + 1 == n ? 0 : k + 1];
            if (p->y > q->y) { const RV *t = p; p = q; q = t; }
            if (!(p->y <= mid && mid < q->y)) continue;
            float u[8], v[8]; values(p, u); values(q, v);
            for (int e = 0; e < 2; e++) { float f = ((e ? b : a) - p->y) / (q->y - p->y); for (int j = 0; j < 8; j++) side[found][e][j] = u[j] + (v[j] - u[j]) * f; }
            found++;
        }
        if (found < 2) continue;
        int l = side[0][0][7] + side[0][1][7] > side[1][0][7] + side[1][1][7];
        static const u8 corner[6][2] = {{0, 0}, {1, 0}, {0, 1}, {0, 1}, {1, 0}, {1, 1}};      /* right?, lower? */
        for (int k = 0; k < 6; k++) {
            int e = corner[k][1];
            GlVertex g = base;
            memcpy(g.l, side[l][e], sizeof g.l); memcpy(g.r, side[!l][e], sizeof g.r);
            g.x = corner[k][0] ? g.r[7] : g.l[7]; g.y = e ? b : a;
            o[m++] = g;
        }
    }
    return m;
}
/* the prepared polygons as triangles, the rear plane first */
static int chip(Hires *h, const Job *J, const Shot *S) {
    u32 n = 0;
    if (!room(h, 3)) return 0;
    for (int k = 0; k < 3; k++) h->gv[n++] = (GlVertex){.x = k == 1 ? 2.0f * (float)J->w : 0, .y = k == 2 ? 2.0f * (float)J->hh : 0, .flags = GF_REAR};
    for (u32 i = 0; i < h->nrp; i++) {
        const RP *P = &h->rp[h->order[i] & 0xFFFFFF];
        if (!room(h, n + 60)) return 0;
        GlVertex b = {.attr = P->attr, .tex = P->rtex, .pltt = P->rpltt,
                      .box = {P->box[0], P->box[1]}, .flags = (P->wire ? GF_WIRE : 0) | (P->mask ? GF_MASK : 0) | (P->wbuf ? GF_WBUF : 0) | (P->edge ? GF_EDGE : 0) | (P->tex ? GF_TEX : 0)};
        if (P->n > 3 && !flat(P)) { n += rows(P, b, h->gv + n); continue; }
        for (int k = 1; k + 1 < P->n; k++)
            for (int j = 0; j < 3; j++) { const RV *c = &P->v[j ? k + j - 1 : 0]; b.x = c->x; b.y = c->y; values(c, b.l); memcpy(b.r, b.l, sizeof b.r); b.r[7] = b.l[7] = 0; h->gv[n++] = b; }
    }
    GlState s = {J->n, J->textures, h->loose, S->disp3d, S->regs, S->tex, S->pal, S->texver, S->palver};
    return gl_layer(h->gl, &s, h->gv, n);
}
static int chip_there(Hires *h) {
    if (!h->gpu) {
        char why[500];
        h->gl = gl_create(why, sizeof why);
        h->gpu = h->gl ? 1 : -1;
        fprintf(stderr, "graphics chip: %s\n", h->gl ? gl_name(h->gl) : why);
    }
    return h->gpu > 0;
}

/* The 3D layer, unless it is there from the last time: a game that makes 20 or 30 of them a second shows each for a few frames. */
static int layer(Hires *h, Job *J, const Shot *S, const Geo *a, const Geo *b, float t) {
    int n = J->n;
    if (!b && h->have.geo == a->seq && h->have.n == n && h->have.gpu == J->gpu && h->have.textures == J->textures && h->have.disp3d == S->disp3d && !memcmp(h->have.regs, S->regs, sizeof h->have.regs) &&
        !memcmp(h->have.texver, S->texver, sizeof h->have.texver) && !memcmp(h->have.palver, S->palver, sizeof h->have.palver)) return 0;
    for (int i = 0; i < 32; i++) J->toon[i] = rgb6(rd16r(S->regs + 0x80 + 2 * i));
    if (b) match(h, a, b);
    prepare(h, S, a, b, t, n, J->gpu);
    if (J->gpu && !chip(h, J, S)) {
        fprintf(stderr, "graphics chip: given up, the processor draws\n");
        h->gpu = -1; J->gpu = 0;
        prepare(h, S, a, b, t, n, 0);
    }
    if (!J->gpu) {
        pool_run(&h->pool, BANDS, band_draw, J);
        if (S->disp3d & 0xA0) pool_run(&h->pool, BANDS, band_finish, J);
    }
    trim(h);
    h->have.geo = b ? 0 : a->seq; h->have.n = n; h->have.gpu = J->gpu; h->have.textures = J->textures; h->have.disp3d = S->disp3d;
    memcpy(h->have.regs, S->regs, sizeof h->have.regs); memcpy(h->have.texver, S->texver, sizeof h->have.texver); memcpy(h->have.palver, S->palver, sizeof h->have.palver);
    return 1;
}

static void picture(Hires *h, const Shot *S, const Geo *a, const Geo *b, float t, const HiresOptions *o, HiresImage out[2]) {
    int n = o->scale < 1 ? 1 : o->scale > HIRES_MAX ? HIRES_MAX : o->scale;
    Job J = {.h = h, .s = S, .n = n, .w = W * n, .hh = H * n, .soften = o->soften, .textures = o->textures};
    J.m = !o->soften || n >= 4 ? n : n == 3 ? 6 : 4;
    h->tick++;
    int three = S->has3d && a, sent = 0;
    J.gpu = three && o->gpu && chip_there(h);
    if (three) layer(h, &J, S, a, b, t);
    for (int i = 0; i < 2; i++) {
        int mine = 0;
        for (int y = 0; y < H; y++) mine |= S->lines[y] && S->screen[y] == i;
        if (o->soften) soften(h, S, i);
        if (three && mine && J.gpu) {
            if (!sent++) {
                GlFrame f = {S->without, S->other, S->kind, S->ea, S->eb, S->lines, S->screen, S->mbm, S->mbf, S->hofs, {S->fb[0], S->fb[1]}, {0, 0}, J.m};
                if (o->soften) { if (i == 0) soften(h, S, 1); f.soft[0] = h->soft[0]; f.soft[1] = h->soft[1]; }
                gl_frame(h->gl, &f);
            }
            out[i] = (HiresImage){0, J.m, 1};
        } else if (three && mine) {
            Screen C = {&J, i, 1};
            pool_run(&h->pool, BANDS, band_compose, &C);
            out[i] = (HiresImage){h->out[i], J.m, 0};
        } else if (o->soften) out[i] = (HiresImage){h->soft[i], 4, 0};
        else { memcpy(h->out[i], S->fb[i], sizeof S->fb[i]); out[i] = (HiresImage){h->out[i], 1, 0}; }
    }
}

/* ---- which moment -------------------------------------------------------------------------------------- */
#define FRAME_NS 16715114.0

int hires_draw(Hires *h, s64 now, const HiresOptions *o, HiresImage out[2]) {
    pthread_mutex_lock(&h->mu);
    u32 last = h->frame;
    const Shot *L = 0;
    for (int i = 0; i < NSHOT; i++) { const Shot *s = h->shot[i]; if (s->frame && s->frame <= last && (!L || s->frame > L->frame)) L = s; }
    if (!L) { pthread_mutex_unlock(&h->mu); return 0; }
    /* how many frames the game takes for one of its 3D frames: the longest of the last few */
    int period = 0, count = 0, span = 0; u32 prev = 0;
    for (u32 i = 0; i < 6 && i < h->seq; i++) {
        const Geo *g = h->geo[(h->seq - i) % NGEO];
        if (g->seq != h->seq - i || !g->first) continue;
        if (prev) { int d = (int)(prev - g->first); if (d >= 1 && d <= 4) { if (d > period) period = d; span += d; count++; } }
        prev = g->first;
    }
    atomic_store(&h->fps3d, L->has3d && count ? (60 * count + span / 2) / span : 0);
    /* 60 pictures a second add nothing to a game that makes 60 itself */
    int smooth = o->smooth && L->has3d && period && !(period == 1 && o->smooth <= 60);
    const Shot *S = L;
    double v = (double)L->frame;
    if (o->smooth) {
        /* frames are finished unevenly but due evenly: the clock follows when they were due */
        double target = (double)L->frame + (double)(now - L->time) / FRAME_NS;
        if (target > (double)L->frame + 1.5) target = (double)L->frame + 1.5;
        if (h->clock_on) h->clock += (double)(now - h->clock_at) / FRAME_NS;
        if (!h->clock_on || fabs(target - h->clock) > 3) h->clock = target; else h->clock += (target - h->clock) * 0.05;
        h->clock_on = 1; h->clock_at = now;
    } else h->clock_on = 0;
    if (smooth) {
        v = h->clock - period - 0.25;
        if (v > (double)L->frame) v = (double)L->frame;
        u32 want = v < 1 ? 1 : (u32)v;
        const Shot *B = 0;
        for (int i = 0; i < NSHOT; i++) { const Shot *s = h->shot[i]; if (s->frame && s->frame <= want && (!B || s->frame > B->frame)) B = s; }
        if (B) S = B;
    }
    const Geo *a = S->has3d ? h->geo[S->geo % NGEO] : 0, *b = 0;
    float t = 0;
    if (a && (a->seq != S->geo || !a->first)) a = 0;
    if (a && smooth) {
        const Geo *g = h->geo[(S->geo + 1) % NGEO];
        if (g->seq == S->geo + 1 && g->first > a->first && g->first - a->first <= 4) {
            t = (float)((v - (double)a->first) / (double)(g->first - a->first));
            t = t < 0 ? 0 : t > 1 ? 1 : t;
            if (t > 0) b = g;
        }
    }
    int same = h->fresh && h->last_frame == S->frame && h->last_geo == S->geo && h->last_t == t && !memcmp(&h->last_o, o, sizeof *o);
    if (same) { pthread_mutex_unlock(&h->mu); memcpy(out, h->last_img, sizeof h->last_img); return 0; }
    h->rd_frame = S->frame; h->rd_geo = a ? a->seq : 0;
    pthread_mutex_unlock(&h->mu);
    picture(h, S, a, b, t, o, out);
    pthread_mutex_lock(&h->mu);
    h->rd_frame = h->rd_geo = 0;
    pthread_mutex_unlock(&h->mu);
    h->last_frame = S->frame; h->last_geo = S->geo; h->last_t = t; h->last_o = *o; h->fresh = 1;
    memcpy(h->last_img, out, sizeof h->last_img);
    return 1;
}

int hires_ahead(Hires *h, const HiresOptions *o) {
    if (o->smooth) return 0;
    pthread_mutex_lock(&h->mu);
    const Shot *S = h->ahead ? h->shot[h->ahead % NSHOT] : 0;
    const Geo *a = S ? h->geo[S->geo % NGEO] : 0;
    if (!a || a->seq != S->geo || !a->first) { pthread_mutex_unlock(&h->mu); return 0; }
    h->rd_frame = h->ahead; h->rd_geo = a->seq;
    pthread_mutex_unlock(&h->mu);
    int n = o->scale < 1 ? 1 : o->scale > HIRES_MAX ? HIRES_MAX : o->scale;
    Job J = {.h = h, .s = S, .n = n, .w = W * n, .hh = H * n, .gpu = o->gpu && chip_there(h), .textures = o->textures};
    h->tick++;
    int drew = layer(h, &J, S, a, 0, 0);
    pthread_mutex_lock(&h->mu);
    h->rd_frame = h->rd_geo = 0;
    pthread_mutex_unlock(&h->mu);
    return drew;
}
int hires_paint(Hires *h, const HiresPaint *p) { return chip_there(h) && gl_paint(h->gl, p); }
void hires_own_effect(Hires *h, const char *source) { if (chip_there(h)) gl_own_effect(h->gl, source); }
int hires_effect(Hires *h, int k) { return chip_there(h) && gl_effect(h->gl, k); }
const char *hires_effect_error(Hires *h) { return h->gpu < 0 ? "the graphics chip can't be used here" : h->gl ? gl_effect_error(h->gl) : ""; }
void hires_rest(Hires *h) { if (h->gl) gl_rest(h->gl); }
int hires_straight(Hires *h) { return h->gl && gl_straight(h->gl); }
int hires_gpu(Hires *h, double *ms, const char **name) {
    *ms = h->gpu > 0 ? gl_ms(h->gl) : 0; *name = h->gpu > 0 ? gl_name(h->gl) : "";
    return h->gpu;
}
void hires_info(Hires *h, int *fps, int *pct) { *fps = atomic_load(&h->fps3d); *pct = atomic_load(&h->pct); }
