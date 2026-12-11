/* usb_cdc.h - port family "usb-cdc": a USB link carrying a CDC (serial) channel, as between the
 * FujiNet 2600 cartridge's ESP32-S3 (the host) and its RP2354A (the device).
 *
 * The four wires are VBUS, D-, D+ and GND (pins 1-4). VBUS and GND are carried as levels, as any
 * wire is. The data lines carry USB packets, which this bench models at the link, as the SIO
 * cable's transfer function models its wires: each end owns a usb_cdc_end_t (port.media) with a
 * byte queue each way, and the cable's model (usb_cdc_link_attach) moves bytes from one end's
 * transmit queue to the other's receive queue at full speed's bulk rate, and only while the
 * channel is up: VBUS present at the device and both ends attached for the enumeration time.
 * D- and D+ themselves are left idle (the J state) on the pins. */
#ifndef LINKS_USB_CDC_H
#define LINKS_USB_CDC_H

#include <stdbool.h>
#include <stdint.h>
#include "graph/block.h"

#define USB_CDC_FAMILY "usb-cdc"
enum { USB_VBUS = 1, USB_DM, USB_DP, USB_GND, USB_PINS = 4 };

#define USB_CDC_QUEUE 4096              /* a power of two */
#define USB_CDC_BYTES_PER_S 1.0e6       /* full-speed bulk, a little under its 1.2 MB/s ceiling */
#define USB_CDC_ENUM_PS 50000000000ull  /* 50 ms from VBUS to a working channel */

typedef struct {
    uint8_t  tx[USB_CDC_QUEUE], rx[USB_CDC_QUEUE];
    uint32_t tx_rd, tx_wr, rx_rd, rx_wr;    /* free-running counts */
    bool     attached;                      /* the end is powered and its USB stack running */
    bool     connected;                     /* the channel is up (set by the link) */
} usb_cdc_end_t;

static inline uint32_t usb_cdc_tx_room(const usb_cdc_end_t *e) { return USB_CDC_QUEUE - (e->tx_wr - e->tx_rd); }
static inline bool usb_cdc_put(usb_cdc_end_t *e, uint8_t b) {
    if (!usb_cdc_tx_room(e)) return false;
    e->tx[e->tx_wr++ & (USB_CDC_QUEUE - 1)] = b;
    return true;
}
static inline int usb_cdc_get(usb_cdc_end_t *e) {
    if (e->rx_rd == e->rx_wr) return -1;
    return e->rx[e->rx_rd++ & (USB_CDC_QUEUE - 1)];
}
/* Drops what is queued either way (a USB stack restarting). */
static inline void usb_cdc_flush(usb_cdc_end_t *e) { e->tx_rd = e->tx_wr; e->rx_rd = e->rx_wr; }

/* Gives a link between two usb-cdc ports its model; false when out of memory. */
bool usb_cdc_link_attach(link_t *l);
/* Save states (graph/state.h): the model of a link usb_cdc_link_attach gave one (its pace and how
 * long the channel has been up). The bytes queued are each end's own (usb_cdc_end_t). */
struct state_out;
struct state_in;
void usb_cdc_link_save(const link_t *l, struct state_out *o);
bool usb_cdc_link_load(link_t *l, struct state_in *in);

#endif
