/* machine.c - the catalog of computers and the connector type names. */
#include "machine.h"
#include <string.h>

extern const machine_ops_t MACHINE_APPLE2PLUS;

static const machine_ops_t *const catalog[] = {
    &MACHINE_APPLE2PLUS,
};

const machine_ops_t *machine_catalog(int index) {
    int n = (int)(sizeof(catalog) / sizeof(catalog[0]));
    return index >= 0 && index < n ? catalog[index] : NULL;
}

const machine_ops_t *machine_find(const char *id) {
    for (int i = 0; machine_catalog(i); i++)
        if (!strcmp(machine_catalog(i)->id, id)) return machine_catalog(i);
    return NULL;
}

const char *port_type_name(port_type_t t) {
    static const char *const names[PORT_TYPE_COUNT] = {
        "none", "Atari SIO", "Atari parallel bus", "Atari cartridge + ECI", "Atari cartridge",
        "Apple II slot", "Disk II 20 pin", "Apple DB-19", "Apple game I/O", "DE-9 joystick",
        "composite video", "Atari monitor jack", "RF", "audio", "cassette", "USB",
    };
    return t >= 0 && t < PORT_TYPE_COUNT ? names[t] : "?";
}
