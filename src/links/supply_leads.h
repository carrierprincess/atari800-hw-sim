/* supply_leads.h - port family "supply-5-12": the three leads of a +5 V / +12 V power supply.
 *
 * The leads the KIM-1 User Manual's figure 2.2 runs from the supply to the application connector
 * (A-1 ground, A-A +5 V, A-N +12 V), as a cable of three wires. On a supply, out[] is what each
 * terminal holds up (DRIVE(S_SUPPLY, ...) while on, nothing while off); on what the leads are
 * screwed to, in[] is what reaches it.
 *
 * The link is tight: a wire carries what is on it at once. */
#ifndef LINKS_SUPPLY_LEADS_H
#define LINKS_SUPPLY_LEADS_H

#define SUPPLY_LEADS_FAMILY "supply-5-12"
enum { SUPPLY_GND = 1, SUPPLY_5V = 2, SUPPLY_12V = 3, SUPPLY_PINS = 3 };

#endif
