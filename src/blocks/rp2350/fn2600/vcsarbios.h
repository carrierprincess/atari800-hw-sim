/* vcsarbios.h -- the Supercharger BIOS vcsmap.h hands to vcsar_reset(). On the cartridge it is
 * compiled into the firmware; it is a ROM image, so here it is the ARBI section of the chip's
 * flash (2048 bytes), and rp2354a_fn2600.c sets the pointer before it prepares a board. A flash
 * without ARBI leaves it NULL, and an AR image is refused as a board the chip does not have.
 */
#ifndef VCSARBIOS_H
#define VCSARBIOS_H

extern const unsigned char *fn2600_arbios;
#define vcsar_bios fn2600_arbios

#endif /* VCSARBIOS_H */
