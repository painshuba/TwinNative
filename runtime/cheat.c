/* TwinNative: Action Replay DS codes, as GBATEK's "DS Cart Cheat Action Replay DS" lists them. They see
 * memory as the ARM7 does. A code that changes the game's program has an effect only on parts that are
 * checked before they run (overlays and code the game copies): the rest was compiled beforehand. */
#include <ctype.h>
#include <stdlib.h>
#include <string.h>
#include "nds.h"
#include "cheat.h"

static int put(Cheats *c, u32 a, u32 b) {
    if (c->n == c->cap) {
        u32 cap = c->cap ? c->cap * 2 : 64;
        void *p = cap > 1u << 20 ? 0 : realloc(c->code, cap * sizeof *c->code);
        if (!p) return 0;
        c->code = p; c->cap = cap;
    }
    c->code[c->n][0] = a; c->code[c->n++][1] = b;
    return 1;
}

int cheat_add(Cheats *c, const char *t) {
    u32 was = c->n, w[2]; int have = 0;
    while (*t) {
        int n = 0;
        while (isxdigit((u8)t[n])) n++;
        if (n == 8) {
            char d[9]; memcpy(d, t, 8); d[8] = 0;
            w[have++] = (u32)strtoul(d, 0, 16);
            if (have == 2) { if (!put(c, w[0], w[1])) break; have = 0; }
        } else if (n) { c->n = was; return -1; }
        t += n ? n : 1;
    }
    if (have || c->n == was) { c->n = was; return -1; }
    if (!put(c, 0xD2000000u, 0)) { c->n = was; return -1; }     /* each code starts afresh */
    return (int)(c->n - was - 1);
}
void cheat_clear(Cheats *c) { free(c->code); memset(c, 0, sizeof *c); }

static u8 *at(Nds *s, u32 a, int write) {
    Cpu *c = &s->arm7;
    if (a >= 0x10000000u) return 0;
    u8 *p = write ? c->wp[a >> PAGE_SHIFT] : c->rp[a >> PAGE_SHIFT];
    return p ? p + (a & 0xFFF) : 0;
}
static u32 rd(Nds *s, u32 a, u32 n) { u32 v = 0; u8 *p = at(s, a &= ~(n - 1), 0); if (p) memcpy(&v, p, n); return v; }
static void wr(Nds *s, u32 a, u32 v, u32 n) { u8 *p = at(s, a &= ~(n - 1), 1); if (p) memcpy(p, &v, n); }

void cheat_run(const Cheats *c, Nds *s) {
    u32 off = 0, data = 0, count = 0, loop = 0, skip = 0, loop_skip = 0, left = 1u << 18, bytes = 1u << 20;   /* left, bytes: a wrong code must not hold the game up; skip: a bit for each open condition, 1 when it failed */
    for (u32 i = 0; i < c->n && left; i++, left--) {
        u32 a = c->code[i][0], v = c->code[i][1], op = a >> 28, x = a & 0x0FFFFFFF;
        if (op >= 3 && op <= 10) {
            u32 where = x ? x : off, ok;
            if (op < 7) { u32 m = rd(s, where, 4); ok = op == 3 ? v > m : op == 4 ? v < m : op == 5 ? v == m : v != m; }
            else { u32 m = rd(s, where, 2) & ~(v >> 16) & 0xFFFF, y = v & 0xFFFF; ok = op == 7 ? y > m : op == 8 ? y < m : op == 9 ? y == m : y != m; }
            skip = skip << 1 | !ok;
            continue;
        }
        u32 sub = a >> 24;
        if (sub == 0xD0) { skip >>= 1; continue; }
        if (sub == 0xD1 || sub == 0xD2) {
            if (count) { count--; skip = loop_skip; i = loop; continue; }
            if (sub == 0xD2) off = data = 0;
            skip = 0;
            continue;
        }
        if (skip) { if (op == 14) i += (v + 7) / 8 < c->n ? (v + 7) / 8 : c->n; continue; }
        switch (op) {
        case 0: wr(s, x + off, v, 4); break;
        case 1: wr(s, x + off, v, 2); break;
        case 2: wr(s, x + off, v, 1); break;
        case 11: off = rd(s, x + off, 4); break;
        case 12: if (sub == 0xC0) { count = v; loop = i; loop_skip = skip; } else if (sub == 0xC6) wr(s, v, off, 4); break;
        case 13:
            switch (sub) {
            case 0xD3: off = v; break;
            case 0xD4: data += v; break;
            case 0xD5: data = v; break;
            case 0xD6: wr(s, v + off, data, 4); off += 4; break;
            case 0xD7: wr(s, v + off, data, 2); off += 2; break;
            case 0xD8: wr(s, v + off, data, 1); off += 1; break;
            case 0xD9: data = rd(s, v + off, 4); break;
            case 0xDA: data = rd(s, v + off, 2); break;
            case 0xDB: data = rd(s, v + off, 1); break;
            case 0xDC: off += v; break;
            default: break;
            }
            break;
        case 14: {
            u32 lines = (v + 7) / 8;
            if (lines > c->n - i - 1) return;
            for (u32 k = 0; k < v && bytes; k++, bytes--) wr(s, x + off + k, ((const u8 *)c->code[i + 1])[k], 1);
            i += lines;
            break; }
        case 15: for (u32 k = 0; k < v && bytes; k++, bytes--) wr(s, x + k, rd(s, off + k, 1), 1); break;
        default: break;
        }
    }
}
