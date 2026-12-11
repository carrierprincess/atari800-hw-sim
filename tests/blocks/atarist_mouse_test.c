/* atarist_mouse_test.c - the ST mouse block at its plug: the quadrature order of each axis, the
 * pace of the wheels, the buttons, and nothing driven without the computer's +5 V. */
#include <stdio.h>

#include "blocks/atarist_mouse/atarist_mouse.h"
#include "links/atari_controller.h"

static int checks, failed;
static void check(bool ok, const char *what) {
    checks++;
    if (!ok) { failed++; printf("FAIL %s\n", what); }
}

static int level(port_t *p, int pin) { return DRV_STRENGTH(p->out[pin]) > S_Z ? DRV_LEVEL(p->out[pin]) : -1; }

int main(void) {
    block_t *m = atarist_mouse_create();
    port_t *p = atarist_mouse_port(m);
    m->cls->settle(m);
    check(level(p, 1) == -1 && level(p, 2) == -1 && level(p, 3) == -1 && level(p, 4) == -1, "no +5 V: the sensors drive nothing");
    p->in[CTRL_5V] = DRIVE(S_SUPPLY, 1);
    m->cls->settle(m);
    check(level(p, 1) == 0 && level(p, 2) == 0 && level(p, 3) == 0 && level(p, 4) == 0, "powered at rest: all four lines low");
    check(level(p, 6) == -1 && level(p, 9) == -1, "buttons up: open");

    /* right: XA (pin 2) leads XB (pin 1) */
    static const int xa[] = { 1, 1, 0, 0 }, xb[] = { 0, 1, 1, 0 };
    atarist_mouse_move(m, 4, 0);
    ps_t t = 0;
    for (int i = 0; i < 4; i++) {
        m->now = t;
        t = m->cls->step(m);
        char what[64];
        snprintf(what, sizeof what, "right step %d: XA %d XB %d", i + 1, xa[i], xb[i]);
        check(level(p, 2) == xa[i] && level(p, 1) == xb[i], what);
        check(level(p, 3) == 0 && level(p, 4) == 0, "right: Y lines still");
    }
    check(t == 4 * 1000000000ull, "one step every millisecond");
    /* up: YB (pin 4) leads YA (pin 3) */
    atarist_mouse_move(m, 0, -2);
    m->now = t; t = m->cls->step(m);
    check(level(p, 4) == 1 && level(p, 3) == 0, "up step 1: YB first");
    m->now = t; t = m->cls->step(m);
    check(level(p, 4) == 1 && level(p, 3) == 1, "up step 2: then YA");
    int dx, dy;
    atarist_mouse_pending(m, &dx, &dy);
    check(dx == 0 && dy == 0, "all steps rolled");

    atarist_mouse_button(m, 0, true);
    check(level(p, 6) == 0 && level(p, 9) == -1, "left button down: pin 6 to ground");
    check(block_set(m, "right", "down") == NULL && level(p, 9) == 0, "right button down: pin 9 to ground");
    check(block_set(m, "left", "up") == NULL && level(p, 6) == -1, "left button up: open");
    check(block_set(m, "move", "3,-1") == NULL, "move parameter");
    atarist_mouse_pending(m, &dx, &dy);
    check(dx == 3 && dy == -1, "move parameter adds steps");
    p->in[CTRL_5V] = DRV_Z;
    m->cls->settle(m);
    check(level(p, 1) == -1 && level(p, 2) == -1 && level(p, 9) == 0, "power gone: sensors stop, the switch still closes");

    printf("%s  atarist_mouse: %d checks, %d failed\n", failed ? "FAIL" : "PASS", checks, failed);
    return failed != 0;
}
