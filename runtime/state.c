/* TwinNative: the whole machine as bytes. The state is Nds with its memories, minus what belongs to this
 * process (pointers, the compiled code, open files) and what the next frame makes anew (the screens). The
 * layout is the structs' own, so a state is good for one version of them: the header says which. */
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include "nds.h"
#include "state.h"

#define STATE_VERSION 1u                /* raise it when a struct changes its meaning but not its size */

typedef struct { u8 *p; u32 n; } Seg;
typedef struct {
    char magic[8];
    u32 version, layout, len, game;     /* layout: a hash of the segments' sizes */
    u32 save_ready, save_size;
    int save_type, save_guessed, save_ir, save_sniff;
} Head;

#define RANGE(base, T, from, to) (Seg){(u8 *)(base) + offsetof(T, from), (u32)(offsetof(T, to) - offsetof(T, from))}
#define REST(base, T, from) (Seg){(u8 *)(base) + offsetof(T, from), (u32)(sizeof(T) - offsetof(T, from))}

static int segments(Nds *s, Seg *o) {
    int n = 0;
    for (int k = 0; k < 2; k++) {
        Cpu *c = k ? &s->arm7 : &s->arm9;
        o[n++] = RANGE(c, Cpu, r, aot);
        o[n++] = RANGE(c, Cpu, dispatches, irq_line);
        o[n++] = REST(c, Cpu, irq_check_addr);
    }
    o[n++] = (Seg){s->ram, 0x400000};
    o[n++] = (Seg){s->vram, 0xA4000};
    o[n++] = RANGE(s, Nds, itcm, vram);
    o[n++] = RANGE(s, Nds, pal, rom);
    o[n++] = RANGE(s, Nds, card_cmd, fb);
    o[n++] = RANGE(s, Nds, time, save);                         /* and the clock */
    o[n++] = REST(&s->save, Save, cnt);
    o[n++] = RANGE(&s->sound, Sound, ch, ring);
    o[n++] = RANGE(&s->g3d, Gpu3d, fifo_cmd, depth);
    o[n++] = (Seg){(u8 *)&s->fw + sizeof s->fw.data, (u32)(sizeof s->fw - sizeof s->fw.data)};
    o[n++] = RANGE(s, Nds, wifi, hi);
    o[n++] = REST(s, Nds, bgref);
    u32 len;
    void *jobs = dsr_bios_jobs(&len);
    o[n++] = (Seg){jobs, len};
    return n;
}

static u32 total(Seg *g, int n, u32 *layout) {
    u32 t = 0, h = 2166136261u;
    for (int i = 0; i < n; i++) { t += g[i].n; h = (h ^ g[i].n) * 16777619u; }
    *layout = h;
    return t;
}
static u32 game_of(Nds *s) { u32 v = 0; if (s->rom_size >= 0x160) memcpy(&v, s->rom + 0x15C, 4); return v; }    /* the header's checksums */

u32 state_size(Nds *s) {
    Seg g[32]; u32 l;
    int n = segments(s, g);
    return (u32)sizeof(Head) + total(g, n, &l) + (s->save.ready ? s->save.size : 0);
}

u32 state_write(Nds *s, u8 *out) {
    Seg g[32];
    int n = segments(s, g);
    Save *v = &s->save;
    Head h;
    memset(&h, 0, sizeof h);
    memcpy(h.magic, "TwinStat", 8);
    h.version = STATE_VERSION;
    total(g, n, &h.layout);
    h.len = state_size(s); h.game = game_of(s);
    h.save_ready = v->ready != 0; h.save_size = v->ready ? v->size : 0;
    h.save_type = v->type; h.save_guessed = v->guessed; h.save_ir = v->ir; h.save_sniff = v->sniff;
    u8 *p = out;
    memcpy(p, &h, sizeof h); p += sizeof h;
    for (int i = 0; i < n; i++) { memcpy(p, g[i].p, g[i].n); p += g[i].n; }
    if (h.save_size) memcpy(p, v->mem, h.save_size);
    return h.len;
}

int state_read(Nds *s, const u8 *in, u32 len, int keep_save) {
    Seg g[32];
    Head h;
    u32 layout;
    int n = segments(s, g);
    if (len < sizeof h) return -1;
    memcpy(&h, in, sizeof h);
    u32 body = total(g, n, &layout);
    if (memcmp(h.magic, "TwinStat", 8) || h.version != STATE_VERSION || h.layout != layout || h.len != len ||
        h.save_size > 0x1000000 || h.save_type < 0 || h.save_type >= SAVE_TYPES || (u64)sizeof h + body + h.save_size != len) return -1;
    if (h.game != game_of(s)) return -2;
    Save *v = &s->save;
    u8 *mem = 0;
    int chip = h.save_ready && !keep_save;
    if (chip && (!v->ready || v->size != h.save_size) && !(mem = malloc(h.save_size ? h.save_size : 1))) return -1;
    const u8 *p = in + sizeof h;
    for (int i = 0; i < n; i++) {
        if (g[i].p != (u8 *)&v->cnt || chip) memcpy(g[i].p, p, g[i].n);
        p += g[i].n;
    }
    if (chip) {
        if (mem) { free(v->mem); v->mem = mem; v->size = h.save_size; v->dirty = 1; }
        else if (memcmp(v->mem, p, h.save_size)) v->dirty = 1;
        if (h.save_size) memcpy(v->mem, p, h.save_size);
        v->ready = 1; v->type = h.save_type; v->guessed = h.save_guessed; v->ir = h.save_ir; v->sniff = h.save_sniff;
    } else {                            /* the chip keeps what it holds and waits for a new command */
        v->selected = 0; v->pos = 0; v->cmd = 0; v->ir_pos = 0; v->cnt = s->auxspicnt; v->frame_len = 0;
        memset(v->latched, 0, sizeof v->latched);
    }
    s->sound.ring_head = s->sound.ring_count = 0;
    nds_remap(s);
    dsr_flush_cache(&s->arm9); dsr_flush_cache(&s->arm7);
    return 0;
}

/* ---- rewind ---- */
#define BLOCK 256u
typedef struct { u32 *at; u8 *was; u32 n; } Step;       /* blocks of the state after it that were different before */
struct Rewind {
    size_t max, used;
    u32 max_steps, len, cap;            /* len: bytes of a state; cap: what the buffers hold */
    u8 *now, *next;
    int have;
    Step *step; u32 first, count;       /* a ring */
};

Rewind *rewind_create(size_t max_bytes, u32 max_steps) {
    Rewind *r = calloc(1, sizeof *r);
    if (!r) return 0;
    r->max = max_bytes; r->max_steps = max_steps ? max_steps : 1;
    r->step = calloc(r->max_steps, sizeof *r->step);
    if (!r->step) { free(r); return 0; }
    return r;
}
static void drop(Rewind *r, u32 i) {
    Step *t = &r->step[i];
    r->used -= (size_t)t->n * (BLOCK + 4);
    free(t->at); free(t->was);
    memset(t, 0, sizeof *t);
}
void rewind_clear(Rewind *r) {
    while (r->count) { drop(r, r->first); r->first = (r->first + 1) % r->max_steps; r->count--; }
    r->have = 0;
}
void rewind_free(Rewind *r) { if (r) { rewind_clear(r); free(r->step); free(r->now); free(r->next); free(r); } }
u32 rewind_steps(const Rewind *r) { return r->have ? r->count + 1 : 0; }
size_t rewind_bytes(const Rewind *r) { return r->used + 2 * (size_t)r->cap; }

void rewind_push(Rewind *r, Nds *s) {
    u32 len = state_size(s), pad = (len + BLOCK - 1) / BLOCK * BLOCK;
    if (len != r->len) rewind_clear(r);
    if (pad > r->cap) {
        free(r->now); free(r->next);
        r->now = calloc(1, pad); r->next = calloc(1, pad);
        r->cap = r->now && r->next ? pad : 0;
        if (!r->cap) { free(r->now); free(r->next); r->now = r->next = 0; r->len = 0; return; }
    }
    r->len = len;
    state_write(s, r->next);
    if (r->have) {
        u32 n = 0, blocks = pad / BLOCK;
        for (u32 b = 0; b < blocks; b++) n += memcmp(r->now + b * BLOCK, r->next + b * BLOCK, BLOCK) != 0;
        size_t bytes = (size_t)n * (BLOCK + 4);
        while (r->count && (r->count == r->max_steps || r->used + bytes > r->max)) { drop(r, r->first); r->first = (r->first + 1) % r->max_steps; r->count--; }
        Step t = {malloc((size_t)n * 4 + 1), malloc((size_t)n * BLOCK + 1), n};
        if (!t.at || !t.was || bytes > r->max) { free(t.at); free(t.was); rewind_clear(r); }     /* start again from here */
        else {
            u32 k = 0;
            for (u32 b = 0; b < blocks && k < n; b++)
                if (memcmp(r->now + b * BLOCK, r->next + b * BLOCK, BLOCK)) { t.at[k] = b; memcpy(t.was + k * BLOCK, r->now + b * BLOCK, BLOCK); k++; }
            r->step[(r->first + r->count++) % r->max_steps] = t;
            r->used += bytes;
        }
    }
    u8 *x = r->now; r->now = r->next; r->next = x;
    r->have = 1;
}

int rewind_pop(Rewind *r, Nds *s) {
    if (!r->have || state_read(s, r->now, r->len, 0)) return 0;
    if (!r->count) { r->have = 0; return 1; }
    u32 i = (r->first + --r->count) % r->max_steps;
    Step *t = &r->step[i];
    for (u32 k = 0; k < t->n; k++) memcpy(r->now + t->at[k] * BLOCK, t->was + k * BLOCK, BLOCK);
    drop(r, i);
    return 1;
}
