/* coleco_cart.c - a ColecoVision cartridge board for one 16K EPROM (see coleco_cart.h).
 *
 * The board is its netlist (board_data.c, from hardware/coleco-cart/coleco-cart.kicad_pcb) on the net
 * solver: the 74LS08 sits on its pads as a chip block, and the edge and the EPROM socket are
 * ports. The board has no clock: it settles when the slot asks it (the slot's link is tight), and
 * then asks its socket again, because an EPROM's data comes its access time after its address. */
#include "coleco_cart.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "board_data.h"
#include "net_sim.h"
#include "chips/ic_models.h"
#include "blocks/ttl/ttl.h"
#include "links/coleco_cart.h"
#include "links/chip_socket.h"

extern const board_data_t bd_coleco_cart;

enum { BP_OPEN, BP_IN, BP_OUT, BP_BOTH, BP_POWER };
typedef struct {
    block_t *chip;
    int      n;
    struct { uint8_t k, kind; int pin; } pins[14];
} bridge_t;

typedef struct {
    port_t  *port;
    int      part;
    drive_t  seen[COLECO_CART_PINS + 1];
    bool     idle;
    bool     plug;              /* the edge: the slot asks, and carries the answer back itself */
} conn_t;

enum { CC_PORT_EDGE, CC_PORT_U1, CC_NPORTS };

typedef struct {
    block_t   blk;
    port_t    ports[CC_NPORTS];
    net_sim_t sim;
    block_t  *gate;             /* U2, the 74LS08 */
    int       gate_part;
    bridge_t  bridge;
    ic_type_t type;
    conn_t    conn[CC_NPORTS];
    int       net_vcc;
    int       vcc;              /* the +5 V net's level when the parts' power was last looked at */
} cc_t;

static cc_t *self(const block_t *b) { return b->self; }

static drive_t net_rest(const net_sim_t *s, int pin) {
    const sim_pin_t *sp = &s->pins[pin];
    if (sp->eff == DRV_Z && sp->root >= 0 && sp->fault != PF_OPEN && !s->nets[sp->root].contention) {
        const sim_net_t *n = &s->nets[sp->root];
        return n->strength > S_Z ? DRIVE(n->strength, n->level) : DRV_Z;
    }
    return net_sim_drive_except((net_sim_t *)s, pin, pin);
}

/* The 74LS08 on its pads: what the nets hold goes in on its pins, what it drives comes out. Its
 * supply is whatever is on the board's +5 V net. */
static void chip_eval(net_sim_t *s, sim_part_t *p) {
    bridge_t *br = p->user;
    block_t *b = br->chip;
    port_t *pt = &b->ports[0];
    for (int i = 0; i < br->n; i++) {
        int k = br->pins[i].k, pin = br->pins[i].pin;
        switch (br->pins[i].kind) {
        case BP_BOTH: {
            drive_t d = net_rest(s, pin);
            pt->in[k] = DRV_STRENGTH(d) > S_Z ? d : DRIVE(S_Z, net_sim_read(s, pin));
            break;
        }
        case BP_POWER: {
            int root = s->pins[pin].root;
            int rail = root >= 0 ? s->nets[root].rail : RAIL_NONE;
            pt->in[k] = DRIVE(S_SUPPLY, rail == RAIL_GND ? 0 : net_sim_read(s, pin));
            break;
        }
        case BP_IN:
            pt->in[k] = DRIVE(S_STRONG, net_sim_read(s, pin));
            break;
        default:
            break;
        }
    }
    b->cls->settle(b);
    for (int i = 0; i < br->n; i++) {
        uint8_t kind = br->pins[i].kind;
        if (kind != BP_OPEN && kind != BP_POWER) net_sim_drive(s, br->pins[i].pin, pt->out[br->pins[i].k]);
    }
}

static void bridge_init(net_sim_t *s, sim_part_t *p, bridge_t *br, block_t *chip) {
    br->chip = chip;
    br->n = 0;
    port_t *pt = &chip->ports[0];
    for (int k = 1; k <= pt->npins && br->n < 14; k++) {
        int pin = part_pin(p, k);
        uint8_t fl = pin >= 0 ? s->pins[pin].flags : 0, kind;
        if (pin < 0) kind = BP_OPEN;
        else if ((fl & PIN_IN) && (fl & PIN_OUT)) kind = BP_BOTH;
        else if (fl & PIN_POWER) kind = BP_POWER;
        else if (fl & PIN_IN) kind = BP_IN;
        else kind = BP_OUT;
        if (kind == BP_OPEN) pt->in[k] = DRV_Z;
        br->pins[br->n].k = (uint8_t)k;
        br->pins[br->n].kind = kind;
        br->pins[br->n].pin = pin;
        br->n++;
    }
}

/* A port's pads: what the board drives on each goes out (leaving out what came in through it),
 * and what the far side drives comes onto the nets. The socket asks the chip in it; the edge only
 * answers, as the slot asks it (the slot's exchange carries the answer back). With nothing
 * plugged in it does nothing, after letting go of what the far side drove. */
static void conn_eval(net_sim_t *s, sim_part_t *p) {
    conn_t *cn = p->user;
    port_t *pt = cn->port;
    if (!pt->link) {
        if (!cn->idle)
            for (int k = 1; k <= pt->npins; k++) {
                int pin = part_pin(p, k);
                cn->seen[k] = pt->in[k];
                if (pin >= 0 && (s->pins[pin].flags & PIN_OUT)) net_sim_drive(s, pin, DRV_Z);
            }
        cn->idle = true;
        return;
    }
    cn->idle = false;
    for (int k = 1; k <= pt->npins; k++) {
        int pin = part_pin(p, k);
        pt->out[k] = pin < 0 ? DRV_Z : net_rest(s, pin);
    }
    if (!cn->plug) port_exchange(pt);
    for (int k = 1; k <= pt->npins; k++) {
        int pin = part_pin(p, k);
        cn->seen[k] = pt->in[k];
        if (pin >= 0 && (s->pins[pin].flags & PIN_OUT)) net_sim_drive(s, pin, pt->in[k]);
    }
}

static bool conn_seat(cc_t *c, conn_t *cn, const char *ref, port_t *pt) {
    net_sim_t *s = &c->sim;
    int part = net_sim_find_part(s, ref);
    if (part < 0 || pt->npins > COLECO_CART_PINS) return false;
    cn->port = pt;
    cn->part = part;
    for (int k = 1; k <= pt->npins; k++) {
        cn->seen[k] = DRV_Z;
        int pin = part_pin(&s->parts[part], k);
        if (pin < 0) continue;
        int root = s->pins[pin].root;
        int rail = root >= 0 ? s->nets[root].rail : RAIL_NONE;
        /* a pad on ground is the board's own; every other pad both drives and is read */
        s->pins[pin].flags = rail != RAIL_NONE ? 0 : (uint8_t)(PIN_IN | PIN_OUT | PIN_SENSE);
    }
    s->parts[part].eval = conn_eval;
    s->parts[part].user = cn;
    return true;
}

static void conn_check(cc_t *c) {
    for (int i = 0; i < CC_NPORTS; i++) {
        conn_t *cn = &c->conn[i];
        if (cn->idle && cn->port->link) { net_sim_mark_dirty(&c->sim, cn->part); continue; }
        if (memcmp(&cn->seen[1], &cn->port->in[1], (size_t)cn->port->npins * sizeof(drive_t)))
            net_sim_mark_dirty(&c->sim, cn->part);
    }
}

/* The parts are powered by what is on the +5 V net: the slot's supply, or nothing. */
static void power_check(cc_t *c) {
    int v = c->net_vcc >= 0 ? (c->sim.nets[c->net_vcc].strength >= S_STRONG && c->sim.nets[c->net_vcc].level) : 0;
    if (v == c->vcc) return;
    c->vcc = v;
    for (int i = 0; i < c->sim.nparts; i++) net_sim_update_part_power(&c->sim, i);
    for (int i = 0; i < c->sim.nparts; i++) if (c->sim.parts[i].eval) net_sim_mark_dirty(&c->sim, i);
}

static void cc_settle(block_t *b) {
    cc_t *c = self(b);
    c->gate->now = b->now;
    conn_check(c);
    /* asked again: the EPROM's answer may have come since it was last asked */
    if (c->ports[CC_PORT_U1].link) net_sim_mark_dirty(&c->sim, c->conn[CC_PORT_U1].part);
    net_sim_settle(&c->sim);
    power_check(c);
    if (c->sim.qhead != c->sim.qtail) net_sim_settle(&c->sim);
}

static int rail_of(const char *net) {
    const char *n = strchr(net, '$') ? strchr(net, '$') + 1 : net;
    return !strcmp(n, "GND") ? RAIL_GND : RAIL_NONE;   /* +5 V comes in from the slot */
}

static int kind_of(const char *ref) {
    const char *r = !strncmp(ref, "CC_", 3) ? ref + 3 : ref;
    if (!strcmp(r, "J1") || !strcmp(r, "U1")) return PART_CONNECTOR;
    if (r[0] == 'U') return PART_IC;
    return PART_OTHER;
}

block_t *coleco_cart_create(char *msg, size_t msglen) {
    cc_t *c = calloc(1, sizeof *c);
    if (!c) { snprintf(msg, msglen, "out of memory"); return NULL; }
    c->blk.cls = &COLECO_CART_BLOCK;
    c->blk.self = c;
    snprintf(c->blk.name, sizeof c->blk.name, "Coleco cart 16K");
    net_sim_init(&c->sim, &bd_coleco_cart, &(net_sim_desc_t){ rail_of, kind_of, 1.0 });
    c->gate = ttl_create(TTL_74LS08);
    c->gate_part = net_sim_find_part(&c->sim, "CC_U2");
    if (!c->gate || c->gate_part < 0) { snprintf(msg, msglen, "the board lacks its 74LS08"); return NULL; }
    c->type = (ic_type_t){ .name = c->gate->name, .pins = TTL_74LS08_PIN_LIST, .eval = chip_eval, .tech = TECH_TTL };
    ic_bind_type(&c->sim, c->gate_part, &c->type);
    bridge_init(&c->sim, &c->sim.parts[c->gate_part], &c->bridge, c->gate);
    c->sim.parts[c->gate_part].user = &c->bridge;
    bool wired = port_init_wires(&c->ports[CC_PORT_EDGE], &c->blk, "EDGE", COLECO_CART_FAMILY, COLECO_CART_PINS) &&
                 port_init_wires(&c->ports[CC_PORT_U1], &c->blk, "U1", SOCKET_DIP28_FAMILY, 28);
    c->ports[CC_PORT_EDGE].tight = c->ports[CC_PORT_U1].tight = true;
    if (!wired || !conn_seat(c, &c->conn[CC_PORT_EDGE], "CC_J1", &c->ports[CC_PORT_EDGE]) ||
        !conn_seat(c, &c->conn[CC_PORT_U1], "CC_U1", &c->ports[CC_PORT_U1])) {
        snprintf(msg, msglen, "a connector could not be wired");
        return NULL;
    }
    c->conn[CC_PORT_EDGE].plug = true;
    c->net_vcc = net_sim_find_net(&c->sim, "CC$+5V");
    c->vcc = -1;
    net_sim_rebuild(&c->sim);
    for (int i = 0; i < c->sim.nparts; i++) if (c->sim.parts[i].eval) net_sim_mark_dirty(&c->sim, i);
    net_sim_settle(&c->sim);
    power_check(c);
    net_sim_settle(&c->sim);
    c->blk.ports = c->ports;
    c->blk.nports = CC_NPORTS;
    snprintf(msg, msglen, "ColecoVision cartridge 16K");
    return &c->blk;
}

port_t *coleco_cart_edge(block_t *b) { return &self(b)->ports[CC_PORT_EDGE]; }
port_t *coleco_cart_socket(block_t *b) { return &self(b)->ports[CC_PORT_U1]; }

static void cc_destroy(block_t *b) {
    cc_t *c = self(b);
    c->gate->cls->destroy(c->gate);
    net_sim_free(&c->sim);
    for (int i = 0; i < CC_NPORTS; i++) port_free(&c->ports[i]);
    free(c);
}

static struct net_sim *cc_sim(block_t *b) { return &self(b)->sim; }

static block_t *create_default(void) {
    char msg[128];
    return coleco_cart_create(msg, sizeof msg);
}

const block_class_t COLECO_CART_BLOCK = {
    .type = "coleco-cart-16k", .title = "ColecoVision cartridge (16K EPROM)",
    .create = create_default, .destroy = cc_destroy, .settle = cc_settle, .sim = cc_sim,
};
