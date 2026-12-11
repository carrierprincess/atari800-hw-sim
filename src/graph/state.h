/* state.h - the whole bench in one file, and back.
 *
 * A bench state holds every block on the bench by type and name, every port's pins, every link
 * (in the bench's own order, with its seat and its model's state), every clock, and each block's
 * own state as the block itself writes it (block_class.save) and reads it back (block_class.load).
 * A board's seated chip blocks (block_class.child) are saved by the graph as blocks of their own,
 * under the board's name and the part they sit on ("C64 1/C64_U7"). No block writes or reads
 * another's state.
 *
 * The file:
 *   "FBSTATE\n", the format (u32), then the bench: its clock, the blocks, the links; then one
 *   record per block. A block's record names its type, its class's state version and the size
 *   of what it wrote for each of its structures, so a state from a build whose block is laid out
 *   differently is refused, naming the block, and never half-loaded.
 *
 * All numbers are little-endian as the machine keeps them: a state file is for the bench that
 * wrote it, on the same kind of machine (x86-64 or WebAssembly, both little-endian). */
#ifndef GRAPH_STATE_H
#define GRAPH_STATE_H

#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "block.h"

#define STATE_MAGIC  "FBSTATE\n"
/* The file's own layout (header, bench, links, records). Each block class has its own version
 * (block_class.state_version) for what its record holds. */
#define STATE_FORMAT 2

typedef struct state_out {
    uint8_t *buf;
    size_t   len, cap;
    bool     failed;                    /* out of memory, or a block that cannot be saved */
    char     why[200];
} state_out_t;

typedef struct state_in {
    const uint8_t *buf;
    size_t   len, at;
    char     why[240];                  /* the first reason the reading failed; "" while it has not */
    const char *who;                    /* the block being read, for the reason */
} state_in_t;

/* ---- writing ---- */
void state_put(state_out_t *o, const void *p, size_t n);
void state_u8(state_out_t *o, uint8_t v);
void state_u32(state_out_t *o, uint32_t v);
void state_u64(state_out_t *o, uint64_t v);
void state_f64(state_out_t *o, double v);
void state_str(state_out_t *o, const char *s);              /* NULL is written as "" */
/* A run of bytes with its length before it. */
void state_blob(state_out_t *o, const void *p, size_t n);
/* Fails the save with a reason (the first one is kept). */
void state_out_fail(state_out_t *o, const char *fmt, ...);
void state_out_free(state_out_t *o);

/* ---- reading: each returns false (or 0) once the reading has failed, and stays failed ---- */
bool     state_get(state_in_t *in, void *p, size_t n);
uint8_t  state_get_u8(state_in_t *in);
uint32_t state_get_u32(state_in_t *in);
uint64_t state_get_u64(state_in_t *in);
double   state_get_f64(state_in_t *in);
bool     state_get_str(state_in_t *in, char *out, size_t cap);
/* A blob of exactly n bytes into p. */
bool     state_get_blob(state_in_t *in, void *p, size_t n);
/* A blob of any length, malloc'd (NULL and *n 0 for an empty one; NULL on failure). */
uint8_t *state_get_blob_alloc(state_in_t *in, size_t *n);
/* Fails the reading with a reason (the first one is kept); returns false. */
bool     state_fail(state_in_t *in, const char *fmt, ...);
static inline bool state_ok(const state_in_t *in) { return !in->why[0]; }

/* ---- a block's own structure ----
 *
 * A block keeps its state in a struct. state_put_struct writes the struct's bytes from `from`
 * to `to` (offsets: a block leaves out its block_t and ports, which the graph saves), with a
 * name and the byte count, the fields listed in `keep` written as zeros. state_get_struct reads them back over the struct, but leaves the
 * fields listed in `keep` as they are: pointers (to the block's buffers, its ports, its own
 * parts), which are this run's, not the saved run's. A byte count that differs from this
 * build's refuses the state, naming the struct. */
typedef struct { size_t off, len; } state_keep_t;
#define STATE_KEEP(type, member) { offsetof(type, member), sizeof(((type *)0)->member) }
#define STATE_KEEP_FROM_TO(type, first, last) \
    { offsetof(type, first), offsetof(type, last) + sizeof(((type *)0)->last) - offsetof(type, first) }

void state_put_struct(state_out_t *o, const char *what, const void *s, size_t from, size_t to,
                      const state_keep_t *keep, int nkeep);
bool state_get_struct(state_in_t *in, const char *what, void *s, size_t from, size_t to,
                      const state_keep_t *keep, int nkeep);

/* ---- the bench ---- */

/* A block's parameter as the state file has it (block_class_t.params): rebuilt with set(). */
#define STATE_MAX_PARAMS 24
typedef struct state_param { char key[32]; char value[160]; } state_param_t;

/* A new block of a class, given its parameters with set(): NULL (why says so) when the class
 * cannot make one or refuses a parameter. */
block_t *state_make_block(const block_class_t *cls, const state_param_t *params, int nparams, char *why, size_t len);

/* What the bench's owner (the page, a test) does for the load: */
typedef struct {
    void *ctx;
    /* A block of this type and name on the bench: the one already there, or a new one made
     * with these parameters (state_make_block does that for a class). NULL when it cannot make
     * one (why says so). */
    block_t *(*make)(void *ctx, const char *type, const char *name, const struct state_param *params, int nparams,
                     char *why, size_t len);
    /* A block on the bench that the state does not have is about to be taken off (graph_remove
     * is done by the load); the owner forgets it and destroys it. May be NULL. */
    void (*drop)(void *ctx, block_t *b);
    /* A link the load has made, before its model's state is read: the owner gives it the model
     * its kind of cable has (an SIO cable), as when it is plugged by hand. May be NULL. */
    void (*link_made)(void *ctx, link_t *l);
    /* A link's model as a named state: kind ("" for none) and its bytes. May be NULL (then a
     * link with a model cannot be saved). */
    const char *(*model_kind)(const link_t *l);
    void (*model_save)(const link_t *l, state_out_t *o);
    const char *(*model_load)(link_t *l, state_in_t *in);
} state_bench_t;

/* Writes the bench. False (o->why says why) when a block on it has no save hook. */
bool graph_state_save(const graph_t *g, const state_bench_t *ops, state_out_t *o);
/* Puts the bench back as the file has it. NULL when done, or why not; a refusal found before
 * anything was changed (format, types, versions, sizes) leaves the bench as it was. */
const char *graph_state_load(graph_t *g, const state_bench_t *ops, const uint8_t *data, size_t len);
/* Checks a state file without loading it: NULL when this build can load it, or why not. */
const char *graph_state_check(const uint8_t *data, size_t len);

#endif
