/* flying_lead.h - a single wire soldered from an upgrade board to a point on a computer's board.
 *
 * Some upgrades need a signal that no socket they plug into carries (the Ultimate1MB takes R/W,
 * PHI2, /RESET and HALT from the CPU's pins). The fitter solders a wire from the upgrade to that
 * point. Both ends are a port of this family with one pin: on the computer, a tap named after the
 * pad it is soldered to ("U8.36"), whose in[1] is the net's level and out[1] what the wire brings
 * back; on the upgrade, the end of its lead. A lead goes to whatever pad it is soldered to: the
 * wrong pad gives the wrong signal.
 *
 * The link is tight, like a socket's. */
#ifndef LINKS_FLYING_LEAD_H
#define LINKS_FLYING_LEAD_H

#define FLYING_LEAD_FAMILY "lead"

#endif
