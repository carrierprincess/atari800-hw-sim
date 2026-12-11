/* atari_sio.h - port family "atari-sio": the Atari 8-bit serial (SIO) connector.
 *
 * The 13 pins by position, as every board here numbers them (the 800's J204, the 800XL's and
 * 130XE's J1, the 810's J107/J108, the FujiNet's J1). The names are the computer's: CLOCK IN,
 * DATA IN, PROCEED and INTERRUPT come in from the devices, open collector, pulled up in the
 * computer; CLOCK OUT, DATA OUT, COMMAND and MOTOR CONTROL go out to them. Pin 10 is the
 * computer's +5 V, which a device reads as "the computer is on" or runs from. */
#ifndef LINKS_ATARI_SIO_H
#define LINKS_ATARI_SIO_H

#include <stdbool.h>
#include <stdint.h>

#define SIO_FAMILY "atari-sio"
#define SIO_PINS 13

enum {
    SIO_CLOCK_IN = 1, SIO_CLOCK_OUT = 2, SIO_DATA_IN = 3, SIO_GND_A = 4, SIO_DATA_OUT = 5,
    SIO_GND_B = 6, SIO_COMMAND = 7, SIO_MOTOR = 8, SIO_PROCEED = 9, SIO_READY = 10,
    SIO_AUDIO_IN = 11, SIO_12V = 12, SIO_INTERRUPT = 13,
};

/* The parts on each line of an SIO jack, read off its board (port_t.parts): the pull-up to +5 V,
 * the series resistor at the jack (ohms; 0 where there is none) and the capacitance to ground
 * (farads). gen changes whenever they are read again. */
typedef struct {
    float r_pull[SIO_PINS + 1], r_series[SIO_PINS + 1], cap[SIO_PINS + 1];
    uint32_t gen;
} sio_jack_parts_t;

/* Reads them off a board (net_sim.c) after its joins, for the jack part jack_part, bumping gen. */
struct net_sim;
void net_sim_line_parts(const struct net_sim *s, int connector_part, int pin, float *r_pull, float *r_series, float *cap);
static inline void sio_jack_parts_read(sio_jack_parts_t *jp, const struct net_sim *s, int jack_part) {
    uint32_t gen = jp->gen + 1;
    for (int pin = 0; pin <= SIO_PINS; pin++) jp->r_pull[pin] = jp->r_series[pin] = jp->cap[pin] = 0;
    if (jack_part >= 0)
        for (int pin = 1; pin <= SIO_PINS; pin++)
            net_sim_line_parts(s, jack_part, pin, &jp->r_pull[pin], &jp->r_series[pin], &jp->cap[pin]);
    jp->gen = gen;
}

/* Lines the computer drives toward the devices. */
static inline bool sio_pin_from_computer(int pin) {
    return pin == SIO_CLOCK_OUT || pin == SIO_DATA_OUT || pin == SIO_COMMAND || pin == SIO_MOTOR;
}
/* Lines the devices pull low toward the computer. */
static inline bool sio_pin_from_device(int pin) {
    return pin == SIO_CLOCK_IN || pin == SIO_DATA_IN || pin == SIO_PROCEED || pin == SIO_INTERRUPT;
}
/* Ground, the two supplies and the audio line: plain conductors. */
static inline bool sio_pin_conductor(int pin) {
    return pin >= 1 && pin <= SIO_PINS && !sio_pin_from_computer(pin) && !sio_pin_from_device(pin);
}

static inline const char *sio_pin_name(int pin) {
    static const char *const names[SIO_PINS + 1] = {
        "", "CLOCK IN", "CLOCK OUT", "DATA IN", "GND", "DATA OUT", "GND", "COMMAND", "MOTOR",
        "PROCEED", "+5V/READY", "AUDIO IN", "+12V", "INTERRUPT" };
    return pin >= 1 && pin <= SIO_PINS ? names[pin] : "";
}

#endif
