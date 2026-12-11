/* usb_power.c - a USB power adapter: see usb_power.h. */
#include "usb_power.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "links/usb_cdc.h"

typedef struct {
    block_t       blk;
    port_t        usb;
    usb_cdc_end_t end;                  /* never attached: there is no USB device in it */
    bool          on;
} psu_t;

static void drive(psu_t *u) {
    u->usb.out[USB_VBUS] = u->on ? DRIVE(S_SUPPLY, 1) : DRV_Z;
    u->usb.out[USB_GND] = DRIVE(S_SUPPLY, 0);
}

static const char *psu_set(block_t *b, const char *key, const char *value) {
    psu_t *u = b->self;
    if (strcmp(key, "power")) return "power";
    if (!strcmp(value, "on")) u->on = true;
    else if (!strcmp(value, "off")) u->on = false;
    else return "on or off";
    drive(u);
    return NULL;
}

block_t *usb_power_create(void) {
    psu_t *u = calloc(1, sizeof *u);
    if (!u) return NULL;
    u->blk.cls = &USB_POWER_BLOCK;
    u->blk.self = u;
    snprintf(u->blk.name, sizeof u->blk.name, "USB power");
    if (!port_init_wires(&u->usb, &u->blk, "USB", USB_CDC_FAMILY, USB_PINS)) { free(u); return NULL; }
    u->usb.media = &u->end;
    u->on = true;
    drive(u);
    u->blk.ports = &u->usb;
    u->blk.nports = 1;
    return &u->blk;
}

static void psu_destroy(block_t *b) {
    psu_t *u = b->self;
    port_free(&u->usb);
    free(u);
}

const block_class_t USB_POWER_BLOCK = {
    .type = "usb-power", .title = "USB power adapter",
    .create = usb_power_create, .destroy = psu_destroy, .set = psu_set,
};
