/* sky.c - the sky over one place: see sky.h. */
#include "sky.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "links/rf_coax.h"

typedef struct {
    block_t  blk;
    port_t   ports[SKY_NPORTS];
    rf_end_t ends[SKY_NPORTS];
    rf_sky_t sky;
} sky_t;

static const char *const port_names[SKY_NPORTS] = { "SKY1", "SKY2", "SKY3", "SKY4" };

static sky_t *self(const block_t *b) { return b->self; }

static void publish(sky_t *s) {
    for (int i = 0; i < SKY_NPORTS; i++) s->ends[i].sky_tx = s->sky;
}

/* Days from 1970-01-01 to a civil date (H. Hinnant's algorithm). */
static long long days_from_civil(int y, int m, int d) {
    y -= m <= 2;
    long long era = (y >= 0 ? y : y - 399) / 400;
    long long yoe = y - era * 400;
    long long doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    long long doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + doe - 719468;
}

/* YYYY-MM-DDTHH:MM:SSZ to seconds since 1970, false when it is not one. */
static bool parse_utc(const char *v, double *out) {
    int y, mo, d, h, mi, s, n = 0;
    if (sscanf(v, "%4d-%2d-%2dT%2d:%2d:%2dZ%n", &y, &mo, &d, &h, &mi, &s, &n) != 6 || n == 0 || v[n]) return false;
    static const int mdays[12] = { 31, 29, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
    bool leap = (y % 4 == 0 && y % 100 != 0) || y % 400 == 0;
    if (y < 1980 || mo < 1 || mo > 12 || d < 1 || d > mdays[mo - 1] || (mo == 2 && d == 29 && !leap) ||
        h > 23 || mi > 59 || s > 59 || h < 0 || mi < 0 || s < 0)
        return false;
    *out = (double)(days_from_civil(y, mo, d) * 86400 + h * 3600 + mi * 60 + s);
    return true;
}

static bool number(const char *v, double lo, double hi, double *out) {
    char *end;
    double x = strtod(v, &end);
    if (end == v || *end || x < lo || x > hi) return false;
    *out = x;
    return true;
}

static const char *sky_set(block_t *b, const char *key, const char *value) {
    sky_t *s = self(b);
    double x;
    if (!strcmp(key, "lat")) {
        if (!number(value, -90, 90, &x)) return "degrees, -90 to 90";
        s->sky.lat_deg = x;
    } else if (!strcmp(key, "lon")) {
        if (!number(value, -180, 180, &x)) return "degrees, -180 to 180";
        s->sky.lon_deg = x;
    } else if (!strcmp(key, "alt")) {
        if (!number(value, -500, 18000, &x)) return "meters, -500 to 18000";
        s->sky.alt_m = x;
    } else if (!strcmp(key, "sats")) {
        if (!number(value, 0, 64, &x) || x != (int)x) return "a whole number, 0 to 64";
        s->sky.sats = (int)x;
    } else if (!strcmp(key, "cn0")) {
        if (!number(value, 0, 60, &x)) return "dB-Hz, 0 to 60";
        s->sky.cn0_dbhz = (float)x;
    } else if (!strcmp(key, "utc")) {
        if (!parse_utc(value, &x)) return "YYYY-MM-DDTHH:MM:SSZ";
        s->sky.utc_at_zero = x;
    } else {
        return "unknown parameter";
    }
    publish(s);
    return NULL;
}

block_t *sky_create(void) {
    sky_t *s = calloc(1, sizeof *s);
    if (!s) return NULL;
    s->blk.cls = &SKY_BLOCK;
    s->blk.self = s;
    snprintf(s->blk.name, sizeof s->blk.name, "Sky");
    for (int i = 0; i < SKY_NPORTS; i++)
        if (!rf_port_init(&s->ports[i], &s->blk, port_names[i], SKY_FAMILY, &s->ends[i])) {
            for (int k = 0; k <= i; k++) port_free(&s->ports[k]);
            free(s);
            return NULL;
        }
    s->blk.ports = s->ports;
    s->blk.nports = SKY_NPORTS;
    s->sky.present = true;
    s->sky.sats = 10;
    s->sky.cn0_dbhz = 45.0f;
    parse_utc("2026-01-01T00:00:00Z", &s->sky.utc_at_zero);
    publish(s);
    return &s->blk;
}

static block_t *create_default(void) { return sky_create(); }

static void sky_plugged(block_t *b, port_t *p) {
    (void)b;
    rf_unplugged(p);
}

static void sky_destroy(block_t *b) {
    sky_t *s = self(b);
    for (int i = 0; i < SKY_NPORTS; i++) port_free(&s->ports[i]);
    free(s);
}

const block_class_t SKY_BLOCK = {
    .type = "sky", .title = "Sky",
    .create = create_default, .destroy = sky_destroy, .plugged = sky_plugged, .set = sky_set,
};
