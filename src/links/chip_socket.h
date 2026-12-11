/* chip_socket.h - a chip socket on a board, and the plugs that go into one.
 *
 * A socket is a wire port named after the board position ("U3", "U34") with one pin per hole,
 * numbered as the chip that belongs there numbers its pins. Its family is the package alone
 * ("dip-20"), because that is all a socket checks: any 20 pin part, or the pin header of an
 * upgrade board, fits a 20 pin socket, whether or not it is the right thing to put there. A
 * smaller package fits too, as it does in a real socket: bottom-justified by default in a board's
 * socket (a 24 pin ROM in a 28 pin socket fills holes 3-26), at the top of a programmer's lever
 * socket (port.top_aligned), or wherever and whichever way round a hand puts it
 * (graph_link_seated).
 *
 * Seen from the board, a pin of the socket carries what the board's net drives (everything on
 * the net but the socket's own pin) out, and whatever the plug drives comes back onto that net.
 * Seen from the plug, in[n] is the level of the net under hole n and out[n] is what the plug
 * puts on it. A plug that has no pin in some hole (a header that fills only half a socket, a
 * single wire pushed into one hole) leaves out[n] at DRV_Z and ignores in[n].
 *
 * The link into a socket is tight: a plug settles in the same cycle the board asks. */
#ifndef LINKS_CHIP_SOCKET_H
#define LINKS_CHIP_SOCKET_H

#define SOCKET_DIP16_FAMILY "dip-16"
#define SOCKET_DIP20_FAMILY "dip-20"
#define SOCKET_DIP24_FAMILY "dip-24"
#define SOCKET_DIP28_FAMILY "dip-28"
#define SOCKET_DIP32_FAMILY "dip-32"
#define SOCKET_DIP40_FAMILY "dip-40"

/* The passive parts a board fits on a socket's holes, for a chip that needs their values (the
 * SID's filter capacitors, a timer's RC): each a capacitance between two holes, or from a hole
 * to ground (b = 0). The socket's port.parts points at one; a chip plugged in reads its far
 * end's. For a chip seated on a board with no link, the board's chip bridge puts it in the
 * chip's own port.parts instead, as it presents runs with port_present_run. NULL: nothing
 * fitted. */
#define SOCKET_MAX_PARTS 16
typedef struct { int a, b; double farads; } socket_cap_t;
typedef struct { int ncaps; socket_cap_t cap[SOCKET_MAX_PARTS]; } socket_parts_t;

/* The farads fitted between holes a and b (b = 0: to ground) as a plugged chip sees them. */
static inline double socket_cap_between(const socket_parts_t *sp, int a, int b) {
    double c = 0;
    if (!sp) return 0;
    for (int i = 0; i < sp->ncaps; i++)
        if ((sp->cap[i].a == a && sp->cap[i].b == b) || (sp->cap[i].a == b && sp->cap[i].b == a)) c += sp->cap[i].farads;
    return c;
}

#endif
