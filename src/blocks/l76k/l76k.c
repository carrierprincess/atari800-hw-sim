/* l76k.c - the Quectel L76KB-A58 GNSS module: see l76k.h.
 *
 * Sources:
 *   [HD]  Quectel, "L76K Hardware Design", V1.0, 2021-10-20: table 2 (performance), table 4
 *         (pinout), 3.2.2 (V_BCKP), 3.3 (power modes), 3.4 (power-up), 4.1.1.1 (UART), 4.1.2
 *         (SET), 4.1.3 (1PPS), 4.2.1 (RESET_N), 5.2.3 (active antenna and VDD_RF).
 *   [SPEC] Quectel, "L76K GNSS Module Specification" V1.5 (2021): default 9600 bps, 1 Hz.
 *   [WS]  Waveshare, "L76K GPS Module" wiki: the PCAS commands of the module's CASIC protocol
 *         (PCAS01 baud rate, PCAS02 update interval, PCAS03 sentence rates, PCAS04 constellations,
 *         PCAS10 restart) and the default sentence set.
 *   Sentences as the module sends them (talker GN for a multi-constellation solution, NMEA 4.1
 *   with a signal id on GSV and a navigational status on RMC, 25.5 in the DOP fields without a
 *   fix) follow module output posted on the Quectel forum ("L76K cold start issues").
 *
 * What it does:
 *   - Power [HD 3.3.2, 3.3.4]: it runs (Continuous mode) while VCC is held up by a supply and a
 *     ground pad is grounded. With VCC gone and V_BCKP up it is in Backup mode: only the RTC
 *     domain lives, keeping time and what the receiver learned (ephemeris, last position). With
 *     both gone, that is lost too. Unpowered, every pad lets go.
 *   - Time to first fix [HD table 2, 3.2.2]: 30 s from a cold start, 2 s from a hot start. A
 *     start is hot when the RTC domain kept its power (VCC or V_BCKP) since an earlier fix;
 *     without it the module starts cold. The parameter "fix time" "fast" makes either 1 s.
 *   - Signal: the module acquires from the sky's signal on RF_IN (rf_sky_t). Acquisition
 *     sensitivity is -148 dBm and tracking -162 dBm [HD table 2]. Against the thermal noise floor
 *     of -174 dBm/Hz and a 2 dB receiver noise figure (a figure chosen here; the data sheet gives
 *     none) that is 24 dB-Hz to acquire and 10 dB-Hz to keep tracking. A 3D fix needs four
 *     satellites. The time to fix counts only while the signal is good enough to acquire; when
 *     it drops below that before a fix, the search starts again. Once fixed, the fix is kept
 *     while the signal can be tracked; when it is lost, the next fix takes a hot start's time,
 *     since the receiver still holds the ephemeris.
 *   - rf_sky_t gives a count of satellites and one C/N0, not which constellation they belong to
 *     nor where each one stands. The module takes them as GPS satellites, numbered 1 upward, and
 *     reports no elevation or azimuth for them; with GPS switched off (PCAS04) it sees none.
 *   - UART [HD 4.1.1.1, SPEC]: 8N1, idle high, 9600 bps by default; 4800 to 115200 by PCAS01.
 *     Every update interval (1 s by default, PCAS02 down to 200 ms, the 5 Hz maximum of
 *     [HD table 2]) it sends GGA, GLL, GSA, GSV, RMC, VTG and ZDA, each at its own PCAS03 rate.
 *     Without a fix the sentences still go, with their fix fields empty. Time fields are filled
 *     once the module knows UTC: from its first fix, and after that from its RTC while the RTC
 *     domain keeps power. Updates line up with the UTC second once time is known; before that
 *     they run from power-up. A sentence that does not fit in the module's output buffer is
 *     dropped.
 *   - The antenna status sentence ($GPTXT ... ANTENNA OK/OPEN/SHORT) is not sent: the module
 *     judges the antenna by the current VDD_RF gives [HD 5.2.3], and the bench's wires carry
 *     levels, not currents.
 *   - RXD: PCAS commands with a correct checksum are taken; anything else is ignored. PCAS00
 *     saves the settings to flash, which a power-up or a reset then loads.
 *   - 1PPS [HD table 2, table 4, 4.1.3]: once fixed, a pulse rising on each UTC second, 100 ms
 *     wide. Driven low otherwise while powered.
 *   - VDD_RF [HD 3.2, table 4]: equal to VCC, a supply out for an active antenna, while VCC is up;
 *     off in Standby. The module does nothing else with the antenna's bias.
 *   - ANTON [HD table 4]: high in Continuous mode, low in Standby.
 *   - WAKE_UP [HD 3.3.3]: pulled up inside; held low, the module is in Standby: RF off, no NMEA,
 *     no 1PPS, VDD_RF off. Released, it returns to Continuous mode and acquires again.
 *   - RESET_N [HD 4.2.1]: pulled up inside; held low for 100 ms or more it resets the module,
 *     which starts again when it is released. A shorter pulse does nothing. While held in reset
 *     the module drives TXD, 1PPS and ANTON with nothing (a choice: the data sheet does not say).
 *   - SET [HD 4.1.2]: read at power-up and reset: open, GPS and BeiDou; low, GPS and GLONASS.
 *     PCAS04 overrides it.
 *   - An open RXD reads as an idle line. */
#include "l76k.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "links/chip_pins.h"
#include "links/rf_coax.h"

enum {
    P_GND1 = 1, P_TXD = 2, P_RXD = 3, P_PPS = 4, P_WAKE = 5, P_VBCKP = 6, P_VCC = 8, P_RESET = 9,
    P_GND2 = 10, P_RFIN = 11, P_GND3 = 12, P_ANTON = 13, P_VDDRF = 14, P_SET = 18,
};

/* Pads read with their strength (the supplies, and the inputs with pull-ups inside) are M; the
 * RF input and the reserved pads are not on any logic net. */
const char L76K_PIN_LIST[] =
    "GND:P TXD:O RXD:M 1PPS:O WAKE_UP:M V_BCKP:M RESERVED:N VCC:M RESET_N:M GND:P RF_IN:N GND:P "
    "ANTON:O VDD_RF:O RESERVED:N RESERVED:N RESERVED:N SET:M";

#define PS_PER_S  1000000000000ull
#define PS_PER_MS 1000000000ull

#define TTFF_COLD_PS (30 * PS_PER_S)
#define TTFF_HOT_PS  (2 * PS_PER_S)
#define TTFF_FAST_PS PS_PER_S
#define PPS_WIDTH_MS 100
#define RESET_MIN_PS (100 * PS_PER_MS)
#define ACQUIRE_DBHZ 24.0f
#define TRACK_DBHZ   10.0f
#define MIN_SATS     4

enum { C_GPS = 1, C_BDS = 2, C_GLO = 4 };      /* the PCAS04 mode is these bits */
enum { S_GGA, S_GLL, S_GSA, S_GSV, S_RMC, S_VTG, S_ZDA, S_ANT, NSENT };

static const uint32_t bauds[6] = { 4800, 9600, 19200, 38400, 57600, 115200 };

typedef struct {
    uint32_t baud;
    uint32_t interval_ms;
    uint8_t  rate[NSENT];               /* every n-th update, 0 for never */
    int      mode;                      /* constellations, 0: from SET */
} cfg_t;

#define TXQ 4096

typedef struct {
    block_t blk;
    port_t  ports[2];
    rf_end_t end;
    bool    fast;

    /* supply and control pins */
    bool    vcc;                        /* Continuous mode power */
    bool    reset_low, in_reset;
    ps_t    reset_since;
    bool    standby;
    int     set_mode;                   /* constellations SET gave at the last start */

    /* the RTC domain and the flash */
    bool    eph_valid, time_valid;
    int64_t zero_ms;                    /* UTC in ms at bench time 0, as the RTC keeps it */
    cfg_t   cfg, saved;
    bool    saved_valid;

    /* navigation */
    bool    fixed;
    int64_t fix_ms;                     /* UTC when the fix was made: 1PPS starts on the next second */
    ps_t    search_ps, last;
    double  lat, lon, alt;
    int     used;

    /* output schedule */
    ps_t    next_epoch;
    uint32_t epochs;

    /* UART */
    uint8_t q[TXQ];
    uint32_t qh, qt;
    bool    tx_busy, txd;
    uint8_t tx_ch;
    ps_t    tx_start;
    uint32_t tx_baud, new_baud;
    int     rx_bit;                     /* -1 idle, else the next bit to sample (0 start .. 9 stop) */
    ps_t    rx_start;
    uint8_t rx_byte;
    char    line[100];
    int     nline;
    bool    pps;
} gnss_t;

static gnss_t *self(const block_t *b) { return b->self; }

static bool supply_high(drive_t d) { return DRV_STRENGTH(d) >= S_STRONG && DRV_LEVEL(d); }
static bool held_low(drive_t d) { return DRV_STRENGTH(d) > S_Z && !DRV_LEVEL(d); }

static bool grounded(const port_t *p) {
    const int g[3] = { P_GND1, P_GND2, P_GND3 };
    for (int i = 0; i < 3; i++) if (DRV_STRENGTH(p->in[g[i]]) >= S_STRONG && !DRV_LEVEL(p->in[g[i]])) return true;
    return false;
}

static cfg_t default_cfg(void) {
    cfg_t c = { 9600, 1000, { 1, 1, 1, 1, 1, 1, 1, 1 }, 0 };
    return c;
}

static int mode_of(const gnss_t *m) { return m->cfg.mode ? m->cfg.mode : m->set_mode; }
static bool running(const gnss_t *m) { return m->vcc && !m->in_reset && !m->standby; }

/* ------------------------------------------------------------------------ */
/* Time                                                                      */
/* ------------------------------------------------------------------------ */

static int64_t utc_ms(const gnss_t *m, ps_t now) { return m->zero_ms + (int64_t)(now / PS_PER_MS); }

/* The next update after now: on the UTC grid once time is known, else from now. */
static ps_t next_epoch_after(const gnss_t *m, ps_t now) {
    int64_t iv = m->cfg.interval_ms;
    if (m->time_valid) {
        int64_t u = utc_ms(m, now);
        int64_t at = (u / iv + 1) * iv - m->zero_ms;
        if (at > 0) return (ps_t)at * PS_PER_MS;
    }
    return now + (ps_t)iv * PS_PER_MS;
}

/* Days since 1970-01-01 to a civil date (H. Hinnant's algorithm). */
static void civil(int64_t days, int *y, int *mo, int *d) {
    days += 719468;
    int64_t era = (days >= 0 ? days : days - 146096) / 146097;
    int64_t doe = days - era * 146097;
    int64_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    int64_t doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    int64_t mp = (5 * doy + 2) / 153;
    *d = (int)(doy - (153 * mp + 2) / 5 + 1);
    *mo = (int)(mp < 10 ? mp + 3 : mp - 9);
    *y = (int)(yoe + era * 400 + (*mo <= 2));
}

/* ------------------------------------------------------------------------ */
/* Starting and stopping                                                     */
/* ------------------------------------------------------------------------ */

static void stop_nav(gnss_t *m) {
    m->fixed = false;
    m->search_ps = 0;
}

static void start(gnss_t *m, ps_t now) {
    const port_t *p = &m->ports[L76K_PORT_PINS];
    m->cfg = m->saved_valid ? m->saved : default_cfg();
    m->set_mode = held_low(p->in[P_SET]) ? (C_GPS | C_GLO) : (C_GPS | C_BDS);
    stop_nav(m);
    m->qh = m->qt = 0;
    m->tx_busy = false;
    m->txd = true;
    m->tx_baud = m->new_baud = m->cfg.baud;
    m->rx_bit = -1;
    m->nline = 0;
    m->pps = false;
    m->epochs = 0;
    m->last = now;
    m->next_epoch = now + (ps_t)m->cfg.interval_ms * PS_PER_MS;
}

/* The supply, RESET_N and WAKE_UP as they stand at now. */
static void controls(gnss_t *m, ps_t now) {
    const port_t *p = &m->ports[L76K_PORT_PINS];
    bool gnd = grounded(p);
    bool vcc = gnd && supply_high(p->in[P_VCC]);
    bool bck = gnd && supply_high(p->in[P_VBCKP]);
    if (!vcc && !bck) {                 /* the RTC domain has lost its power: SRAM and time gone */
        m->eph_valid = false;
        m->time_valid = false;
    }
    if (vcc && !m->vcc) {
        m->vcc = true;
        m->in_reset = m->reset_low = m->standby = false;
        start(m, now);
    } else if (!vcc && m->vcc) {
        m->vcc = false;
        stop_nav(m);
    }
    if (!m->vcc) return;

    if (held_low(p->in[P_RESET])) {
        if (!m->reset_low) { m->reset_low = true; m->reset_since = now; }
        if (!m->in_reset && now - m->reset_since >= RESET_MIN_PS) {
            m->in_reset = true;
            stop_nav(m);
        }
    } else {
        m->reset_low = false;
        if (m->in_reset) {
            m->in_reset = false;
            m->standby = false;
            start(m, now);
        }
    }

    bool sb = held_low(p->in[P_WAKE]);
    if (sb && !m->standby) {
        m->standby = true;
        stop_nav(m);
        m->qh = m->qt = 0;
        m->tx_busy = false;
        m->txd = true;
        m->pps = false;
    } else if (!sb && m->standby) {
        m->standby = false;
        m->last = now;
        m->next_epoch = next_epoch_after(m, now);
    }
}

/* ------------------------------------------------------------------------ */
/* Navigation                                                                */
/* ------------------------------------------------------------------------ */

static ps_t ttff(const gnss_t *m) {
    if (m->fast) return TTFF_FAST_PS;
    return m->eph_valid ? TTFF_HOT_PS : TTFF_COLD_PS;
}

/* The satellites the receiver sees on its input, 0 when none can be acquired. */
static int seen(const gnss_t *m, float need) {
    const rf_sky_t *s = &m->end.sky_rx;
    if (!s->present || !(mode_of(m) & C_GPS) || s->cn0_dbhz < need) return 0;
    return s->sats;
}

static void navigate(gnss_t *m, ps_t now, ps_t dt) {
    const rf_sky_t *s = &m->end.sky_rx;
    bool was = m->fixed;
    if (m->fixed) {
        if (seen(m, TRACK_DBHZ) < MIN_SATS) stop_nav(m);
    } else if (seen(m, ACQUIRE_DBHZ) >= MIN_SATS) {
        m->search_ps += dt;
        if (m->search_ps >= ttff(m)) {
            m->fixed = true;
            m->eph_valid = true;
        }
    } else {
        m->search_ps = 0;
    }
    if (m->fixed) {
        m->time_valid = true;
        m->zero_ms = llround(s->utc_at_zero * 1000.0);
        m->lat = s->lat_deg;
        m->lon = s->lon_deg;
        m->alt = s->alt_m;
        m->used = s->sats > 12 ? 12 : s->sats;
        if (!was) m->fix_ms = utc_ms(m, now);
    }
}

/* ------------------------------------------------------------------------ */
/* NMEA out                                                                  */
/* ------------------------------------------------------------------------ */

static uint32_t queued(const gnss_t *m) { return m->qt - m->qh; }

/* Sends one sentence: '$', the body, '*', its checksum, CR LF. */
static void sentence(gnss_t *m, const char *body) {
    uint8_t cs = 0;
    for (const char *c = body; *c; c++) cs ^= (uint8_t)*c;
    char s[300];
    int n = snprintf(s, sizeof s, "$%s*%02X\r\n", body, cs);
    if (n <= 0 || n >= (int)sizeof s || queued(m) + (uint32_t)n > TXQ) return;
    for (int i = 0; i < n; i++) m->q[m->qt++ % TXQ] = (uint8_t)s[i];
}

static const char *talker(const gnss_t *m) {
    int c = mode_of(m);
    if (c == C_GPS) return "GP";
    if (c == C_BDS) return "BD";
    if (c == C_GLO) return "GL";
    return "GN";
}

/* ddmm.mmmm or dddmm.mmmm, and the hemisphere. */
static void angle(char *out, size_t len, double deg, int width) {
    long long t = llround(fabs(deg) * 600000.0);
    snprintf(out, len, "%0*lld%02lld.%04lld", width, t / 600000, (t % 600000) / 10000, t % 10000);
}

static void put_epoch(gnss_t *m, ps_t now) {
    char b[256], tm[40] = "", date[40] = "", lat[32] = "", lon[32] = "", zda[48] = ",,,,";
    const char *tk = talker(m);
    if (m->time_valid) {
        int64_t u = utc_ms(m, now);
        int64_t ms = u % 86400000, days = u / 86400000;
        int y, mo, d;
        civil(days, &y, &mo, &d);
        snprintf(tm, sizeof tm, "%02d%02d%02d.%03d", (int)(ms / 3600000), (int)(ms / 60000 % 60),
                 (int)(ms / 1000 % 60), (int)(ms % 1000));
        snprintf(date, sizeof date, "%02d%02d%02d", d, mo, y % 100);
        snprintf(zda, sizeof zda, "%02d,%02d,%04d,00,00", d, mo, y);
    }
    char ns = m->lat < 0 ? 'S' : 'N', ew = m->lon < 0 ? 'W' : 'E';
    if (m->fixed) {
        angle(lat, sizeof lat, m->lat, 2);
        angle(lon, sizeof lon, m->lon, 3);
    }
    bool due[NSENT];
    for (int i = 0; i < NSENT; i++) due[i] = m->cfg.rate[i] && m->epochs % m->cfg.rate[i] == 0;

    if (due[S_GGA]) {
        if (m->fixed)
            snprintf(b, sizeof b, "%sGGA,%s,%s,%c,%s,%c,1,%02d,,%.1f,M,,M,,", tk, tm, lat, ns, lon, ew, m->used, m->alt);
        else
            snprintf(b, sizeof b, "%sGGA,%s,,,,,0,00,25.5,,,,,,", tk, tm);
        sentence(m, b);
    }
    if (due[S_GLL]) {
        if (m->fixed) snprintf(b, sizeof b, "%sGLL,%s,%c,%s,%c,%s,A,A", tk, lat, ns, lon, ew, tm);
        else snprintf(b, sizeof b, "%sGLL,,,,,%s,V,N", tk, tm);
        sentence(m, b);
    }
    /* one GSA and one GSV group per constellation in use; the sky's satellites are GPS */
    static const struct { int bit; const char *tk; int id; } con[3] = { { C_GPS, "GP", 1 }, { C_BDS, "BD", 4 }, { C_GLO, "GL", 2 } };
    int listed = m->fixed ? seen(m, TRACK_DBHZ) : seen(m, ACQUIRE_DBHZ);
    int snr = (int)lroundf(m->end.sky_rx.cn0_dbhz);
    if (snr > 99) snr = 99;
    if (due[S_GSA])
        for (int c = 0; c < 3; c++) {
            if (!(mode_of(m) & con[c].bit)) continue;
            int n = snprintf(b, sizeof b, "%sGSA,A,%d", tk, m->fixed ? 3 : 1);
            int used = m->fixed && con[c].bit == C_GPS ? m->used : 0;
            for (int k = 0; k < 12; k++) {
                if (k < used) n += snprintf(b + n, sizeof b - (size_t)n, ",%02d", k + 1);
                else n += snprintf(b + n, sizeof b - (size_t)n, ",");
            }
            snprintf(b + n, sizeof b - (size_t)n, m->fixed ? ",,,,%d" : ",25.5,25.5,25.5,%d", con[c].id);
            sentence(m, b);
        }
    if (due[S_GSV])
        for (int c = 0; c < 3; c++) {
            if (!(mode_of(m) & con[c].bit)) continue;
            int n_sv = con[c].bit == C_GPS ? listed : 0;
            int msgs = n_sv ? (n_sv + 3) / 4 : 1;
            for (int g = 0; g < msgs; g++) {
                int n = snprintf(b, sizeof b, "%sGSV,%d,%d,%02d", con[c].tk, msgs, g + 1, n_sv);
                for (int k = g * 4; k < n_sv && k < g * 4 + 4; k++)
                    n += snprintf(b + n, sizeof b - (size_t)n, ",%02d,,,%02d", k + 1, snr);
                snprintf(b + n, sizeof b - (size_t)n, ",0");
                sentence(m, b);
            }
        }
    if (due[S_RMC]) {
        if (m->fixed) snprintf(b, sizeof b, "%sRMC,%s,A,%s,%c,%s,%c,0.00,,%s,,,A,V", tk, tm, lat, ns, lon, ew, date);
        else snprintf(b, sizeof b, "%sRMC,%s,V,,,,,,,%s,,,N,V", tk, tm, date);
        sentence(m, b);
    }
    if (due[S_VTG]) {
        if (m->fixed) snprintf(b, sizeof b, "%sVTG,,T,,M,0.00,N,0.00,K,A", tk);
        else snprintf(b, sizeof b, "%sVTG,,,,,,,,,N", tk);
        sentence(m, b);
    }
    if (due[S_ZDA]) {
        snprintf(b, sizeof b, "%sZDA,%s,%s", tk, tm, zda);
        sentence(m, b);
    }
}

/* ------------------------------------------------------------------------ */
/* UART                                                                      */
/* ------------------------------------------------------------------------ */

static ps_t bit_at(uint32_t baud, ps_t start, unsigned half_bits) {
    return start + (ps_t)half_bits * PS_PER_S / (2ull * baud);
}

static void transmit(gnss_t *m, ps_t now) {
    for (;;) {
        if (!m->tx_busy) {
            m->tx_baud = m->new_baud;
            if (!queued(m)) { m->txd = true; return; }
            m->tx_ch = m->q[m->qh++ % TXQ];
            m->tx_busy = true;
            m->tx_start = now;
        }
        unsigned k = (unsigned)((now - m->tx_start) * m->tx_baud / PS_PER_S);
        if (k < 10) {
            m->txd = k == 0 ? false : k == 9 ? true : (m->tx_ch >> (k - 1)) & 1;
            return;
        }
        /* the next character follows the stop bit straight away */
        ps_t end = bit_at(m->tx_baud, m->tx_start, 20);
        m->tx_busy = false;
        m->tx_baud = m->new_baud;
        if (!queued(m)) { m->txd = true; return; }
        m->tx_ch = m->q[m->qh++ % TXQ];
        m->tx_busy = true;
        m->tx_start = end;
    }
}

static int hexval(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;
}

/* The fields after the command name, split at commas (empty fields kept). */
static int fields(char *s, char *f[], int max) {
    int n = 0;
    while (s && n < max) {
        f[n++] = s;
        s = strchr(s, ',');
        if (s) *s++ = 0;
    }
    return n;
}

static void command(gnss_t *m, ps_t now) {
    char *l = m->line;
    char *star = strchr(l, '*');
    if (l[0] != '$' || !star || hexval(star[1]) < 0 || hexval(star[2]) < 0) return;
    uint8_t cs = 0;
    for (char *c = l + 1; c < star; c++) cs ^= (uint8_t)*c;
    if (cs != (uint8_t)(hexval(star[1]) << 4 | hexval(star[2]))) return;
    *star = 0;
    if (strncmp(l + 1, "PCAS", 4)) return;
    char *f[20];
    int n = fields(l + 1, f, 20);
    int id = atoi(f[0] + 4);
    int arg = n > 1 && *f[1] ? atoi(f[1]) : -1;
    switch (id) {
    case 0:                             /* save the settings to flash */
        m->saved = m->cfg;
        m->saved_valid = true;
        break;
    case 1:                             /* baud rate */
        if (arg >= 0 && arg <= 5) {
            m->cfg.baud = bauds[arg];
            m->new_baud = bauds[arg];
        }
        break;
    case 2:                             /* update interval in ms */
        if (arg == 1000 || arg == 500 || arg == 250 || arg == 200) {
            m->cfg.interval_ms = (uint32_t)arg;
            m->next_epoch = next_epoch_after(m, now);
        }
        break;
    case 3:                             /* rates of GGA, GLL, GSA, GSV, RMC, VTG, ZDA, ANT */
        for (int i = 0; i < NSENT && i + 1 < n; i++)
            if (*f[i + 1] && f[i + 1][0] >= '0' && f[i + 1][0] <= '9') m->cfg.rate[i] = (uint8_t)atoi(f[i + 1]);
        break;
    case 4:                             /* constellations */
        if (arg >= 1 && arg <= 7) m->cfg.mode = arg;
        break;
    case 10:                            /* restart: 0 hot, 1 warm, 2 cold, 3 cold with factory settings */
        if (arg < 0 || arg > 3) break;
        if (arg >= 1) m->eph_valid = false;     /* no warm start figure in the data sheet: a warm start
                                                 * takes the cold start's time */
        if (arg >= 2) m->time_valid = false;
        if (arg == 3) {
            m->cfg = default_cfg();
            m->saved_valid = false;
            m->new_baud = m->cfg.baud;
        }
        stop_nav(m);
        break;
    default:
        break;
    }
}

static void received(gnss_t *m, uint8_t c, ps_t now) {
    if (c == '$') m->nline = 0;
    if (c == '\r' || c == '\n') {
        if (m->nline) {
            m->line[m->nline] = 0;
            command(m, now);
        }
        m->nline = 0;
        return;
    }
    if (m->nline < (int)sizeof m->line - 1) m->line[m->nline++] = (char)c;
    else m->nline = 0;
}

static void receive(gnss_t *m, ps_t now) {
    bool low = held_low(m->ports[L76K_PORT_PINS].in[P_RXD]);
    if (m->rx_bit < 0) {
        if (low) { m->rx_bit = 0; m->rx_start = now; m->rx_byte = 0; }
        return;
    }
    uint32_t baud = m->cfg.baud;
    while (m->rx_bit >= 0 && now >= bit_at(baud, m->rx_start, (unsigned)(2 * m->rx_bit + 1))) {
        int k = m->rx_bit;
        if (k == 0 && !low) { m->rx_bit = -1; return; }     /* a glitch, not a start bit */
        if (k >= 1 && k <= 8 && !low) m->rx_byte |= (uint8_t)(1u << (k - 1));
        if (k == 9) {
            if (!low) received(m, m->rx_byte, now);         /* a low stop bit: a framing error */
            m->rx_bit = -1;
            return;
        }
        m->rx_bit++;
    }
}

/* ------------------------------------------------------------------------ */
/* Pins and the block                                                        */
/* ------------------------------------------------------------------------ */

static void put_pins(gnss_t *m) {
    port_t *p = &m->ports[L76K_PORT_PINS];
    chip_release(p);
    if (!m->vcc) return;
    if (!m->standby) chip_out(p, P_VDDRF, DRIVE(S_SUPPLY, 1));
    if (m->in_reset) return;
    chip_bit(p, P_TXD, m->standby ? true : m->txd);
    chip_bit(p, P_PPS, !m->standby && m->pps);
    chip_bit(p, P_ANTON, !m->standby);
}

static void l76k_settle(block_t *b) {
    gnss_t *m = self(b);
    controls(m, b->now);
    put_pins(m);
}

static ps_t step_len(const gnss_t *m) {
    if (!m->vcc) return L76K_STEP_PS;
    uint32_t baud = m->cfg.baud > m->tx_baud ? m->cfg.baud : m->tx_baud;
    ps_t s = PS_PER_S / baud / 4;
    return s < L76K_STEP_PS ? s : L76K_STEP_PS;
}

static ps_t l76k_step(block_t *b) {
    gnss_t *m = self(b);
    ps_t now = b->now;
    controls(m, now);
    if (running(m)) {
        ps_t dt = now > m->last ? now - m->last : 0;
        navigate(m, now, dt);
        receive(m, now);
        if (now >= m->next_epoch) {
            put_epoch(m, now);
            m->epochs++;
            m->next_epoch = next_epoch_after(m, now);
        }
        transmit(m, now);
        int64_t u = utc_ms(m, now);
        m->pps = m->fixed && u % 1000 < PPS_WIDTH_MS && u - u % 1000 >= m->fix_ms;
    } else {
        m->pps = false;
    }
    m->last = now;
    put_pins(m);
    return now + step_len(m);
}

static void l76k_plugged(block_t *b, port_t *p) {
    (void)b;
    if (p->media) rf_unplugged(p);
}

static const char *l76k_set(block_t *b, const char *key, const char *value) {
    gnss_t *m = self(b);
    if (!strcmp(key, "fix time")) {
        if (!strcmp(value, "datasheet")) m->fast = false;
        else if (!strcmp(value, "fast")) m->fast = true;
        else return "datasheet or fast";
        return NULL;
    }
    return "unknown parameter";
}

bool l76k_running(const block_t *b) { return running(self(b)); }
bool l76k_has_fix(const block_t *b) { return self(b)->fixed; }

block_t *l76k_create(void) {
    gnss_t *m = calloc(1, sizeof *m);
    if (!m) return NULL;
    m->blk.cls = &L76K_BLOCK;
    m->blk.self = m;
    snprintf(m->blk.name, sizeof m->blk.name, "L76KB-A58");
    if (!port_init_wires(&m->ports[L76K_PORT_PINS], &m->blk, "PINS", "pins-l76kb-a58", L76K_NPADS) ||
        !rf_port_init(&m->ports[L76K_PORT_RF], &m->blk, "RF_IN", RF_GNSS_FAMILY, &m->end)) {
        port_free(&m->ports[0]);
        port_free(&m->ports[1]);
        free(m);
        return NULL;
    }
    m->blk.ports = m->ports;
    m->blk.nports = 2;
    m->cfg = default_cfg();
    m->rx_bit = -1;
    m->txd = true;
    return &m->blk;
}

static block_t *create_default(void) { return l76k_create(); }

static void l76k_destroy(block_t *b) {
    gnss_t *m = self(b);
    port_free(&m->ports[0]);
    port_free(&m->ports[1]);
    free(m);
}

const block_class_t L76K_BLOCK = {
    .type = "l76kb-a58", .title = "Quectel L76KB-A58 GNSS module",
    .create = create_default, .destroy = l76k_destroy, .step = l76k_step, .settle = l76k_settle,
    .plugged = l76k_plugged, .set = l76k_set,
};
