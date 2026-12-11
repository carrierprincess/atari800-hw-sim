/* machine.h - what every computer on the bench has in common.
 *
 * The bench holds separate objects: computers, drives, network adapters, displays, adapters.
 * Each has ports (its real connectors) and nothing joins two objects except a cable between two
 * ports. A computer is an object that also has a keyboard, takes files and can be run a frame
 * at a time; this is the part of it the window, the command line and the tests talk to, so
 * that none of them needs to know whose computer it is. */
#ifndef MACHINE_H
#define MACHINE_H

#include <stdbool.h>
#include <stdint.h>

/* Connector types. Two ports can be joined by a plain cable when their types match; anything
 * else needs an adapter object with one port of each type. */
typedef enum {
    PORT_NONE = 0,
    PORT_ATARI_SIO,         /* 13 pin serial bus */
    PORT_ATARI_PBI,         /* 800XL parallel bus, 50 pin edge */
    PORT_ATARI_ECI,         /* 130XE cartridge + enhanced cartridge interface */
    PORT_ATARI_CART,
    PORT_APPLE_SLOT,        /* Apple II 50 pin peripheral slot */
    PORT_APPLE_DISK20,      /* Disk II 20 pin ribbon header */
    PORT_APPLE_DB19,        /* SmartPort / external drive */
    PORT_APPLE_GAME16,      /* 16 pin game I/O socket */
    PORT_JOY_DE9,
    PORT_VIDEO_RCA,         /* composite video */
    PORT_VIDEO_DIN5,        /* Atari monitor jack */
    PORT_RF_RCA,            /* modulated TV signal */
    PORT_AUDIO,
    PORT_CASSETTE,
    PORT_USB,
    PORT_TYPE_COUNT
} port_type_t;

const char *port_type_name(port_type_t t);

typedef struct {
    const char *name;       /* as printed on the case or the board: "SIO", "SLOT 6", "VIDEO OUT" */
    port_type_t type;
    bool        female;
    int         pins;
    const char *part_ref;   /* the connector's reference on the object's board, or NULL */
} port_desc_t;

typedef struct machine machine_t;

typedef struct {
    const char *id;             /* command line and saved-setup name: "atari800xl", "apple2plus" */
    const char *maker;          /* catalog group: "Atari", "Apple" */
    const char *name;           /* "800XL", "II Plus" */
    machine_t *(*create)(void);
    void   (*destroy)(machine_t *m);
    void   (*power_on)(machine_t *m);
    void   (*run_frame)(machine_t *m);
    double (*cpu_hz)(const machine_t *m);
    int    (*frame_cycles)(const machine_t *m);
    /* Keyboard: a character as the host typed it. Returns false if the machine has no such key. */
    bool   (*type_char)(machine_t *m, int ch);
    bool   (*keys_idle)(const machine_t *m);         /* ready for the next type_char */
    bool   (*load_file)(machine_t *m, const char *path, char *msg, int msglen);
    void   (*print_text)(const machine_t *m);        /* what is on the screen, as text */
    void   (*cpu_regs)(const machine_t *m, char *buf, int len);
    const port_desc_t *(*ports)(const machine_t *m, int *count);
    /* The picture as the video circuit made it, RGBA, for the direct view. */
    const uint32_t *(*screen)(const machine_t *m, int *w, int *h);
} machine_ops_t;

struct machine {
    const machine_ops_t *ops;
};

/* The catalog: every computer that can be put on the bench. */
const machine_ops_t *machine_catalog(int index);     /* NULL past the end */
const machine_ops_t *machine_find(const char *id);

#endif
