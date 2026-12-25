/* TwinNative: the whole machine as bytes (save states, reset, rewind). Between two nds_run_frame calls only. */
#ifndef STATE_H
#define STATE_H
#include "dsr.h"
struct Nds;

u32 state_size(struct Nds *s);                  /* bytes state_write needs now (it depends on the save chip) */
u32 state_write(struct Nds *s, u8 *out);
/* 0: done. Otherwise nothing changed: -1 not a state, or another version's; -2 another game's.
 * keep_save: the save chip stays as it is now (a reset). */
int state_read(struct Nds *s, const u8 *in, u32 len, int keep_save);

/* Recent states, of which each but the newest is kept as what differs from the one after it. */
typedef struct Rewind Rewind;
Rewind *rewind_create(size_t max_bytes, u32 max_steps);
void rewind_push(Rewind *r, struct Nds *s);
int rewind_pop(Rewind *r, struct Nds *s);       /* one step back; 0 when there is none left */
void rewind_clear(Rewind *r);
void rewind_free(Rewind *r);
u32 rewind_steps(const Rewind *r);
size_t rewind_bytes(const Rewind *r);
#endif
