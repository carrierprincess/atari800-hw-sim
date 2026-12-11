/* block.h - the bench is a graph of blocks joined by links.
 *
 * A block is one thing on the bench: a computer, a disk drive, a network adapter, a video
 * board, a cartridge, a television. It owns its board, its nets, its chips and all of its state,
 * and knows nothing about what it is plugged into: the outside reaches it only through its
 * ports, and it reaches the outside only through them. What is inside is the block's business;
 * any processor, any logic family, or no digital parts at all.
 *
 * A port is a typed opening in a block:
 *   PORT_WIRES   a connector's pins. Each pin is driven from both sides at once, with a level
 *                and a strength, so buses, open-collector lines and supplies all work.
 *   PORT_SIGNAL  a sampled signal going one way: composite video, RF on a cable, audio.
 *   PORT_MEDIA   something put into a slot: a disk, a tape, a cartridge image.
 * Ports join only when they are of the same kind and the same family ("atari-sio",
 * "composite-ntsc"), and of opposite direction when the kind has one.
 *
 * A link joins two ports and is the only path between two blocks. A plain link passes what
 * each end drives straight to the other. A link may have a model of its own (a cable's
 * resistance, capacitance and delay; a modulator; a tuner) by giving a transfer function.
 *
 * The graph holds the blocks and the links and moves time forward. It holds no block's state.
 *
 * Time is in picoseconds, the same for every block, so machines with different clocks sit on
 * one bench. Each block advances by its own step (one machine cycle, one sample, ...).
 */
#ifndef CORE_BLOCK_H
#define CORE_BLOCK_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "wire.h"

typedef struct block block_t;
typedef struct port port_t;
typedef struct link link_t;
typedef struct graph graph_t;
struct state_out;
struct state_in;
typedef uint64_t ps_t;                  /* picoseconds since the bench was switched on */

typedef enum { PORT_WIRES, PORT_SIGNAL, PORT_MEDIA } port_kind_t;
typedef enum { PORT_BOTH, PORT_OUT, PORT_IN } port_dir_t;

/* A run of samples on a signal port. The writer owns the buffer; wr counts every sample ever
 * written, so a reader that keeps its own count sees exactly what it missed. */
typedef struct {
    float   *buf;
    uint32_t size;                      /* a power of two */
    uint64_t wr;
    double   rate;                      /* samples per second */
} signal_t;

struct port {
    const char *name;                   /* as on the block: "SIO", "J3", "MONITOR" */
    const char *family;                 /* what fits what: "atari-sio", "composite-ntsc" */
    port_kind_t kind;
    port_dir_t  dir;
    block_t    *owner;
    link_t     *link;                   /* NULL while nothing is plugged in */
    /* A socket a plug goes straight into (a cartridge slot, a controller jack): any link made to
     * it is tight. */
    bool        tight;
    /* A chip socket ("dip-N") that holds a smaller package with its pin 1 at the top row, as a
     * programmer's ZIF lever socket does; a board socket holds one bottom-justified, its last
     * rows filled (graph_link_seated). */
    bool        top_aligned;

    /* PORT_WIRES: pins are numbered from 1; entry 0 is unused. */
    int      npins;
    drive_t *out;                       /* what this block puts on each pin */
    drive_t *in;                        /* what the link presents to this block on each pin */
    /* The analog run each pin puts out beside its level (graph/wire.h), from port_init_runs;
     * NULL for a port with no analog pins. Entry 0 is unused. */
    pin_run_t *run;
    /* For a chip seated on a board (no link on this port): the run its board's net presents on
     * each pin, set by the board's chip bridge (port_present_run), with room for a sum of current
     * outputs; from port_init_runs. port_in_run reads it when the port has no link. */
    const pin_run_t **in_run;
    pin_run_t *in_sum;
    /* The electrical parts on the connector's lines, read off the block's board, of the type the
     * family's header in links/ gives; NULL when the family has none. A cable's model reads them. */
    const void *parts;

    /* PORT_SIGNAL. An output may feed several inputs, each reader keeping its own place. */
    signal_t *sig;                      /* PORT_OUT: the block's own; PORT_IN: the link's, or NULL */
    /* A signal whose samples are made for each reader as it asks (a video jack): the writer's
     * source, of the type the family's header in links/ gives. PORT_IN: the link's, or NULL. */
    void *src;

    /* PORT_MEDIA */
    void *media;
};

/* What every kind of block can be asked. A hook a block has no use for is NULL. */
typedef struct block_class {
    const char *type;                   /* "atari800xl", "fujinet", "tv-ntsc" */
    const char *title;                  /* as shown on the bench */
    block_t *(*create)(void);
    void     (*destroy)(block_t *b);
    /* Its own supply: the wall plug, the power switch, the USB lead. */
    void     (*power)(block_t *b, bool on);
    /* Moves the block forward by one of its own steps and returns the time it has reached. The
     * block reads its ports' inputs as they stand and leaves its outputs as they end up. */
    ps_t     (*step)(block_t *b);
    /* Works out what the block drives now that its ports' inputs have changed, with no time
     * passing. Needed by a block that sits on a bus through a tight link. */
    void     (*settle)(block_t *b);
    /* A link was plugged into, or pulled out of, one of its ports. */
    void     (*plugged)(block_t *b, port_t *p);
    /* For the bench window and the instruments; NULL for a block with no board to show. */
    const struct board_data *(*board)(block_t *b);
    struct net_sim          *(*sim)(block_t *b);
    /* The KiCad file of the block's board, as a path inside the project, for the window to draw
     * the board from; NULL for a block with no such file. A block may have this picture before
     * it has board data or a simulation of its own. */
    const char              *(*board_file)(block_t *b);
    /* Whether the block gets anything from outside other than through a linked port: NULL when
     * all is well, or what it receives with no cable to carry it. For graph_audit. */
    const char              *(*audit)(block_t *b);
    /* Sets one of the block's own parameters ("standard" to "PAL"), as a GNU Radio block's
     * parameter is set on that block. NULL when it took it, or why not. */
    const char              *(*set)(block_t *b, const char *key, const char *value);
    /* Save states (graph/state.h). The version of what save writes, bumped whenever that
     * changes, so a state from another build is refused rather than misread; save writes the
     * block's own state (not its ports, which the graph saves) and load reads it back over a
     * block of the same type, returning NULL or why not. A block without them cannot be saved. */
    uint32_t                  state_version;
    void                     (*save)(block_t *b, struct state_out *o);
    const char              *(*load)(block_t *b, struct state_in *in);
    /* For a board: the i-th chip block seated on it and the part it sits on ("C64_U7"; where
     * may be NULL), NULL past the last. The graph saves and loads each as a block of its own. */
    block_t                 *(*child)(block_t *b, int i, const char **where);
    /* The block's own parameters as they stand (part, kind, standard, model, switches), each
     * given to put as set() takes it, so a block made fresh and given them all with set() is
     * the same block: what a saved bench is rebuilt from. NULL for a block with none. */
    void                     (*params)(block_t *b, void (*put)(void *ctx, const char *key, const char *value),
                                       void *ctx);
} block_class_t;

struct block {
    const block_class_t *cls;
    char    name[24];                   /* this one: "D1", "FujiNet", "TV 2" */
    port_t *ports;
    int     nports;
    ps_t    now;                        /* how far this block has run */
    void   *self;                       /* the block's own state; nobody else looks */
};

/* A link's own model: called with both ends' out[] current, it fills both ends' in[]. dt is the
 * time since it was last called. */
typedef void (*link_transfer_fn)(link_t *l, ps_t dt);

struct link {
    port_t *a, *b;
    bool    tight;                      /* no delay: both blocks are settled together (a bus, a socket) */
    link_transfer_fn transfer;          /* NULL: each end sees what the other drives */
    void   *model;                      /* the transfer function's state: owned by the link, freed with it */
    ps_t    at;                         /* when it last carried */
    /* A chip package in a chip socket of more pins, or turned round: seat[k] is the socket pin
     * under pin k of `plug` (k = 1..n, the plug's pin count; entry 0 unused), and seat[n + 1 + j]
     * the plug pin over socket pin j (0: an empty hole). NULL when every pin is in its own hole.
     * Owned by the link. */
    int16_t *seat;
    port_t  *plug;
};

#define GRAPH_MAX_BLOCKS 128
#define GRAPH_MAX_LINKS  256

struct graph {
    block_t *blocks[GRAPH_MAX_BLOCKS];
    int      nblocks;
    link_t   links[GRAPH_MAX_LINKS];
    int      nlinks;
    ps_t     now;                       /* every block has reached at least this */
};

void     graph_init(graph_t *g);
/* Puts a block on the bench. The graph does not own it. */
bool     graph_add(graph_t *g, block_t *b);
/* Takes a block off the bench, pulling every link out of it first. */
void     graph_remove(graph_t *g, block_t *b);

port_t  *block_port(block_t *b, const char *name);
/* Why two ports cannot be joined, or NULL if they can. */
const char *link_refusal(const port_t *a, const port_t *b);
link_t  *graph_link(graph_t *g, port_t *a, port_t *b);
/* The pin count of a chip package or socket family ("dip-28" is 28), or 0 for any other family.
 * A chip socket takes a package of its own pin count or fewer. */
int      dip_pins(const char *family);
/* Puts a chip package into a chip socket (both of a "dip-N" family) the way a hand can: its pin 1
 * `rows` rows down from the socket's pin 1 (-1: where it goes by default, the top for a
 * top_aligned socket and bottom-justified for any other), and turned round when `reversed`. The
 * package's pins then sit in the socket's holes under them; holes left empty carry nothing.
 * graph_link is graph_link_seated(g, a, b, -1, false). NULL when it will not go in (see
 * link_refusal), or rows puts pins past the socket's end. */
link_t  *graph_link_seated(graph_t *g, port_t *a, port_t *b, int rows, bool reversed);
void     graph_unlink(graph_t *g, port_t *p);

/* Checks that the bench is made of blocks and links only: every link joins two ports that name
 * it, of blocks that are on the bench, and no block takes anything from outside except through a
 * linked port (block_class.audit). Returns the number of faults found; the first is described in
 * why (which may be NULL). */
int      graph_audit(const graph_t *g, char *why, size_t len);
/* Sets a block's parameter through its class: NULL when the block took it, or why not. */
const char *block_set(block_t *b, const char *key, const char *value);

/* Carries every link once: each port's in[] is brought up to date from the other end's out[]. */
void     graph_carry(graph_t *g);
/* For a block in the middle of its own step: brings a wire port's in[] up to date with what the
 * far end drives in answer to out[] as it now stands, with no time passing. Through a tight
 * link the far block settles first, so a bus read completes within the cycle that asked. */
void     port_exchange(port_t *p);
/* (A far block settled by port_exchange, or by a tight link after a step, is first brought up to
 * the time of the block that asked, so a settle reads `now` as the moment its inputs changed.) */
/* The same for several of a block's ports at once, as when one plug spans several of them (an
 * upgrade board in several chip sockets): every link carries, each far block settles once, and
 * every link carries again. */
void     ports_exchange(port_t *const *ps, int n);
/* For a block that sets the pace of what is plugged into one of its ports: the link carries, the
 * far block runs one step of its own on what it then sees, and the link carries again with that
 * step's time gone by. */
void     port_step_far(port_t *p);
/* Runs the bench until every block has reached `until`. The block furthest behind steps next,
 * and the links carry between steps. */
void     graph_run(graph_t *g, ps_t until);
/* While one block (pacer, a computer) runs for span and steps what is cabled to it (directly by
 * port_step_far, and further along by those blocks in turn): runs every block not cabled to it,
 * directly or through others, for the same span on its own clock, so a device with no cable to
 * the pacer keeps running on its own supply. A stopgap until one graph
 * step runs every block (docs/blocks-and-interfaces.md). */
void     graph_run_beside(graph_t *g, const block_t *pacer, ps_t span);

/* For a block's own use: set up `n` wire ports' pin arrays, or a signal output's buffer. */
bool     port_init_wires(port_t *p, block_t *owner, const char *name, const char *family, int npins);
bool     port_init_signal(port_t *p, block_t *owner, const char *name, const char *family, port_dir_t dir,
                          double rate, uint32_t size);
/* A signal output with a source in place of a sample buffer (see port.src). */
bool     port_init_source(port_t *p, block_t *owner, const char *name, const char *family, void *src);
/* Gives a wire port's pins their analog runs (port.run), each empty. */
bool     port_init_runs(port_t *p);

/* The analog run presented to the block on pin k: what the far end of the port's link puts on the
 * matching pin (through a chip seated off its own holes too), or, for a chip seated on a board (no
 * link), what the board's net carries there (port.in_run). NULL for none. */
const pin_run_t *port_in_run(const port_t *p, int k);
void     port_free(port_t *p);

#endif
