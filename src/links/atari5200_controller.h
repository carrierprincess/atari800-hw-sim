/* atari5200_controller.h - port family "atari5200-controller": the Atari 5200's 15 pin controller
 * jack and the CX52 controller's plug.
 *
 * The pins, as the jack numbers them:
 *   1-4   keypad column strobes: 1 the right column (3 6 9 #), 2 the middle (2 5 8 0), 3 the left
 *         (1 4 7 *), 4 the function keys (START PAUSE RESET)
 *   5-8   keypad row data: 5 the bottom row (* 0 #), 6 (7 8 9 RESET), 7 (4 5 6 PAUSE), 8 the top
 *         row (1 2 3 START)
 *   9     +CAV, the pots' supply, switched on by the console
 *   10    POT X (horizontal), 11 POT Y (vertical): each pot's wiper, into the console's timing
 *         capacitor
 *   12    +5 V   13 the lower fire buttons (to POKEY's /KR2)   14 the upper fire buttons (TRIG)
 *   15    ground
 * A key joins its column strobe to its row; the console grounds the one column it scans and
 * reads the row it selects, so a pressed key reads low there. A fire button joins its pin to
 * ground.
 *
 * The pot lines carry a resistance, which no pin level can: the electrical parts at each end
 * (the controller's pots; the console's series resistors, timing capacitors and the POKEY input's
 * threshold) are offered on the ports (port_t.parts, a52_ctrl_parts_t), and the CX52's cable, a
 * link model (a5200_cable.h), charges each capacitor through its pot from +CAV and gives the
 * console the line's level against the threshold. */
#ifndef LINKS_ATARI5200_CONTROLLER_H
#define LINKS_ATARI5200_CONTROLLER_H

#define A52_CTRL_FAMILY "atari5200-controller"
#define A52_CTRL_PINS 15

enum {
    A52K_COL2 = 1, A52K_COL1 = 2, A52K_COL0 = 3, A52K_COL3 = 4,
    A52K_ROW3 = 5, A52K_ROW2 = 6, A52K_ROW1 = 7, A52K_ROW0 = 8,
    A52K_CAV = 9, A52K_POTX = 10, A52K_POTY = 11, A52K_5V = 12, A52K_LOWER = 13, A52K_TRIG = 14,
    A52K_GND = 15,
};

/* Column strobe and row data pins by index (column 0 the left, row 0 the top). */
static const int a52_ctrl_col[4] = { A52K_COL0, A52K_COL1, A52K_COL2, A52K_COL3 };
static const int a52_ctrl_row[4] = { A52K_ROW0, A52K_ROW1, A52K_ROW2, A52K_ROW3 };

/* What each end puts on the pot lines. A controller's end: the resistance from +CAV to each
 * wiper, in ohms (index 0 X, 1 Y; a negative value for a line left open). The console's end: the
 * series resistance and the timing capacitance on each line, and the voltage at which the POKEY
 * input reads high. */
typedef struct {
    float r_pot[2];
    float r_series[2], c_timing[2];
    float v_threshold;
} a52_ctrl_parts_t;

static inline const char *a52_ctrl_pin_name(int pin) {
    static const char *const names[A52_CTRL_PINS + 1] = {
        "", "COL 2", "COL 1", "COL 0", "COL 3", "ROW 3", "ROW 2", "ROW 1", "ROW 0", "+CAV", "POT X", "POT Y",
        "+5V", "LOWER FIRE", "TRIG", "GND" };
    return pin >= 1 && pin <= A52_CTRL_PINS ? names[pin] : "";
}

#endif
