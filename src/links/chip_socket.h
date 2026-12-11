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

#endif
