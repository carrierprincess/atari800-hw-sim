/* kim1_edge.h - the KIM-1's two 44 contact edge connectors (22 per side, 0.156 inch).
 *
 * Each connector's contacts are numbered 1-22 on one side and lettered A-Z (without G, I, O, Q)
 * on the other, as the KIM-1 User Manual's figures 3.9 and 3.10 give them. On a port they are
 * pins 1-22 for the numbered side and 23-44 for A, B, C, ... Z in that order.
 *
 *   "kim1-application"  the application connector: the 6530-003's ports, K0-K5 and K7, DECODE
 *                       ENABLE, the keypad's rows and columns, the TTY loop and the cassette.
 *   "kim1-expansion"    the expansion connector: the processor's buses and control lines. */
#ifndef LINKS_KIM1_EDGE_H
#define LINKS_KIM1_EDGE_H

#define KIM1_APP_FAMILY "kim1-application"
#define KIM1_EXP_FAMILY "kim1-expansion"
#define KIM1_EDGE_PINS  44

/* The port pin of a contact: "14" or "K". 0 for a name that is not a contact. */
static inline int kim1_edge_pin(const char *c) {
    static const char letters[] = "ABCDEFHJKLMNPRSTUVWXYZ";
    if (c[0] >= '1' && c[0] <= '9') {
        int n = c[0] - '0';
        if (c[1] >= '0' && c[1] <= '9') n = n * 10 + c[1] - '0';
        return n >= 1 && n <= 22 ? n : 0;
    }
    for (int i = 0; letters[i]; i++) if (c[0] == letters[i] && !c[1]) return 23 + i;
    return 0;
}

#endif
