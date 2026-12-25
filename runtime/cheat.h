/* TwinNative: Action Replay DS codes, run once a frame. */
#ifndef CHEAT_H
#define CHEAT_H
#include "dsr.h"
struct Nds;
typedef struct { u32 (*code)[2]; u32 n, cap; } Cheats;

/* Adds one code: pairs of eight hex digits, other text ignored. Lines added, or -1 when digits are missing. */
int cheat_add(Cheats *c, const char *text);
void cheat_clear(Cheats *c);
void cheat_run(const Cheats *c, struct Nds *s);
#endif
