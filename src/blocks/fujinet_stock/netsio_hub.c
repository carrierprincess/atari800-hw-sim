/* netsio_hub.c - the computer's end of NetSIO: see netsio_hub.h.
 *
 * From the FujiNet project (fujinet-emulator-bridge/fujinet-bridge/netsiohub/hub.py, commit
 * 59d41f803cfbc42e2232cf1278e1abfd977bda6b), written again in C: the client's credit, the sync
 * request and its matching answer, the sequence byte on every message to the device, data from
 * the device dropped while a sync waits, and an ACK-carrying sync answer that comes with no
 * request pending passed on as a plain data byte. */
#define _GNU_SOURCE
#include "netsio_hub.h"

#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#define DEFAULT_CREDIT   3
#define QUEUE_LEN        64          /* the hub's own queue holds 8; credit keeps it near 3 */
#define ALIVE_EXPIRATION 30.0        /* seconds without a word from the device */

struct netsio_hub {
    int fd, port;
    pthread_t reader;
    bool running;
    pthread_mutex_t mu;
    pthread_cond_t cv;

    /* the device */
    bool connected;
    struct sockaddr_in dev;
    int credit;                      /* the credit the hub last knows the device to have */
    double expire_at;
    uint8_t sn;                      /* sequence byte on every message to the device */

    /* the sync request waiting for its answer */
    bool sync_pending, sync_done, sync_ack;
    uint8_t sync_sn, sync_byte;
    uint16_t sync_write_size;

    /* messages for the computer */
    netsio_msg_t q[QUEUE_LEN];
    int q_head, q_count;
    volatile int waiting;            /* q_count, read without the lock */

    netsio_stats_t st;
    FILE *trace;
};

static double now_s(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec + t.tv_nsec * 1e-9;
}

static void trace(netsio_hub_t *h, char dir, const uint8_t *buf, size_t n) {
    FILE *f = h->trace;
    if (!f) return;
    fprintf(f, "%.6f %c", now_s(), dir);
    for (size_t i = 0; i < n; i++) fprintf(f, " %02X", buf[i]);
    fputc('\n', f);
    fflush(f);
}

static void send_to(netsio_hub_t *h, const struct sockaddr_in *to, const uint8_t *buf, size_t n) {
    trace(h, '>', buf, n);
    sendto(h->fd, buf, n, MSG_NOSIGNAL, (const struct sockaddr *)to, sizeof *to);
}

static void send1(netsio_hub_t *h, const struct sockaddr_in *to, uint8_t id) { send_to(h, to, &id, 1); }

/* hub.py credit_clients: when the queue has room for two, a device that has run out is given
 * what room there is. Called with the lock held. */
static void credit_device(netsio_hub_t *h) {
    int credit = DEFAULT_CREDIT - h->q_count;
    if (!h->connected || credit < 2 || h->credit > 0) return;
    h->credit = credit;
    uint8_t m[2] = { NETSIO_CREDIT_UPDATE, (uint8_t)credit };
    send_to(h, &h->dev, m, 2);
}

static void enqueue(netsio_hub_t *h, uint8_t id, const uint8_t *arg, int n) {
    if (h->q_count == QUEUE_LEN) { h->st.dropped++; return; }
    netsio_msg_t *m = &h->q[(h->q_head + h->q_count) % QUEUE_LEN];
    m->id = id;
    m->len = (uint16_t)(n < 0 ? 0 : n > NETSIO_MSG_MAX ? NETSIO_MSG_MAX : n);
    if (m->len) memcpy(m->arg, arg, m->len);
    h->q_count++;
    __atomic_store_n(&h->waiting, h->q_count, __ATOMIC_RELEASE);
}

static bool same_peer(const struct sockaddr_in *a, const struct sockaddr_in *b) {
    return a->sin_addr.s_addr == b->sin_addr.s_addr && a->sin_port == b->sin_port;
}

/* One datagram from the device (hub.py NetSIOHandler.handle and NetSIOHub.handle_device_msg). */
static void handle(netsio_hub_t *h, const uint8_t *d, int n, const struct sockaddr_in *from) {
    if (n < 1) return;
    trace(h, '<', d, (size_t)n);
    uint8_t id = d[0];
    const uint8_t *arg = d + 1;
    int na = n - 1;
    pthread_mutex_lock(&h->mu);
    bool known = h->connected && same_peer(from, &h->dev);
    if (id >= NETSIO_DEVICE_DISCONNECT) {
        switch (id) {
        case NETSIO_DEVICE_DISCONNECT:
            if (known) { h->connected = false; pthread_cond_broadcast(&h->cv); }
            break;
        case NETSIO_DEVICE_CONNECT:
            h->dev = *from;
            h->connected = true;
            h->expire_at = now_s() + ALIVE_EXPIRATION;
            h->credit = DEFAULT_CREDIT;
            { uint8_t m[2] = { NETSIO_CREDIT_UPDATE, DEFAULT_CREDIT }; send_to(h, from, m, 2); }
            break;
        case NETSIO_PING_REQUEST:
            send1(h, from, NETSIO_PING_RESPONSE);           /* always, connected or not */
            break;
        case NETSIO_ALIVE_REQUEST:
            if (known) { h->expire_at = now_s() + ALIVE_EXPIRATION; send1(h, from, NETSIO_ALIVE_RESPONSE); }
            break;
        case NETSIO_CREDIT_STATUS:
            if (known && na >= 1) {
                if (h->credit <= 10) h->credit = arg[0];    /* threshold 10: always taken */
                credit_device(h);
            }
            break;
        default:
            break;
        }
        pthread_mutex_unlock(&h->mu);
        return;
    }
    if (!known) { pthread_mutex_unlock(&h->mu); return; }
    h->expire_at = now_s() + ALIVE_EXPIRATION;
    h->st.from_device++;
    if (h->sync_pending) {
        if (id == NETSIO_SYNC_RESPONSE && na >= 1 && arg[0] == h->sync_sn) {
            h->sync_pending = false;
            h->sync_done = true;
            h->sync_ack = na >= 2 && arg[1] != 0;
            h->sync_byte = na >= 3 ? arg[2] : 0;
            h->sync_write_size = (uint16_t)(na >= 5 ? arg[3] | arg[4] << 8 : 0);
            pthread_cond_broadcast(&h->cv);
            pthread_mutex_unlock(&h->mu);
            return;
        }
        if (id == NETSIO_DATA_BYTE || id == NETSIO_DATA_BLOCK) {   /* hub.py: "discarding" */
            h->st.dropped++;
            pthread_mutex_unlock(&h->mu);
            return;
        }
    }
    if (id == NETSIO_SYNC_RESPONSE) {
        /* nobody waits for it: an ACK byte inside goes on as a plain byte; an empty one is nothing */
        if (na >= 3 && arg[1] != 0) enqueue(h, NETSIO_DATA_BYTE, &arg[2], 1);
    } else {
        enqueue(h, id, arg, na);
    }
    pthread_mutex_unlock(&h->mu);
}

static void *reader(void *p) {
    netsio_hub_t *h = p;
    uint8_t buf[NETSIO_MSG_MAX + 16];
    while (__atomic_load_n(&h->running, __ATOMIC_ACQUIRE)) {
        struct sockaddr_in from;
        socklen_t fl = sizeof from;
        ssize_t n = recvfrom(h->fd, buf, sizeof buf, 0, (struct sockaddr *)&from, &fl);
        if (n > 0) handle(h, buf, (int)n, &from);
        else if (n < 0 && errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR) break;
        pthread_mutex_lock(&h->mu);
        if (h->connected && now_s() > h->expire_at) { h->connected = false; pthread_cond_broadcast(&h->cv); }
        pthread_mutex_unlock(&h->mu);
    }
    return NULL;
}

netsio_hub_t *netsio_hub_open(void) {
    netsio_hub_t *h = calloc(1, sizeof *h);
    if (!h) return NULL;
    h->fd = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    if (h->fd < 0) { free(h); return NULL; }
    struct sockaddr_in a = { .sin_family = AF_INET, .sin_addr.s_addr = htonl(INADDR_LOOPBACK) };
    socklen_t al = sizeof a;
    struct timeval tv = { 0, 100000 };          /* the reader wakes now and then to stop or expire */
    if (bind(h->fd, (struct sockaddr *)&a, sizeof a) < 0 ||
        getsockname(h->fd, (struct sockaddr *)&a, &al) < 0 ||
        setsockopt(h->fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv) < 0) {
        close(h->fd);
        free(h);
        return NULL;
    }
    h->port = ntohs(a.sin_port);
    pthread_mutex_init(&h->mu, NULL);
    pthread_condattr_t ca;
    pthread_condattr_init(&ca);
    pthread_condattr_setclock(&ca, CLOCK_MONOTONIC);
    pthread_cond_init(&h->cv, &ca);
    pthread_condattr_destroy(&ca);
    h->running = true;
    if (pthread_create(&h->reader, NULL, reader, h)) {
        close(h->fd);
        free(h);
        return NULL;
    }
    return h;
}

void netsio_hub_close(netsio_hub_t *h) {
    if (!h) return;
    __atomic_store_n(&h->running, false, __ATOMIC_RELEASE);
    pthread_join(h->reader, NULL);
    close(h->fd);
    pthread_cond_destroy(&h->cv);
    pthread_mutex_destroy(&h->mu);
    free(h);
}

int netsio_hub_port(const netsio_hub_t *h) { return h->port; }

bool netsio_hub_connected(const netsio_hub_t *h) {
    return __atomic_load_n(&h->connected, __ATOMIC_ACQUIRE);
}

void netsio_hub_drop(netsio_hub_t *h) {
    pthread_mutex_lock(&h->mu);
    h->connected = false;
    h->q_count = 0;
    __atomic_store_n(&h->waiting, 0, __ATOMIC_RELEASE);
    pthread_cond_broadcast(&h->cv);
    pthread_mutex_unlock(&h->mu);
}

/* Called with the lock held. */
static void send_locked(netsio_hub_t *h, uint8_t id, const uint8_t *arg, int n) {
    if (!h->connected) return;
    uint8_t buf[NETSIO_MSG_MAX + 4];
    if (n > NETSIO_MSG_MAX) n = NETSIO_MSG_MAX;
    buf[0] = id;
    if (n > 0) memcpy(buf + 1, arg, (size_t)n);
    buf[1 + n] = h->sn++;                       /* hub.py send_to_all: "TODO test only", but sent */
    send_to(h, &h->dev, buf, (size_t)n + 2);
    h->st.to_device++;
}

void netsio_hub_send(netsio_hub_t *h, uint8_t id, const uint8_t *arg, int n) {
    pthread_mutex_lock(&h->mu);
    send_locked(h, id, arg, n);
    pthread_mutex_unlock(&h->mu);
}

bool netsio_hub_sync(netsio_hub_t *h, uint8_t id, const uint8_t *arg, int n, int timeout_ms,
                     uint8_t *ack, uint16_t *write_size) {
    pthread_mutex_lock(&h->mu);
    h->st.syncs++;
    h->q_count = 0;                             /* hub.py handle_host_msg_sync: clear_queue */
    __atomic_store_n(&h->waiting, 0, __ATOMIC_RELEASE);
    if (!h->connected) { pthread_mutex_unlock(&h->mu); return false; }
    uint8_t buf[NETSIO_MSG_MAX + 1];
    if (n > NETSIO_MSG_MAX - 1) n = NETSIO_MSG_MAX - 1;
    if (n > 0) memcpy(buf, arg, (size_t)n);
    h->sync_sn = (uint8_t)(h->sync_sn + 1);
    buf[n] = h->sync_sn;
    h->sync_pending = true;
    h->sync_done = false;
    send_locked(h, id, buf, n + 1);
    struct timespec until;
    clock_gettime(CLOCK_MONOTONIC, &until);
    until.tv_sec += timeout_ms / 1000;
    until.tv_nsec += (long)(timeout_ms % 1000) * 1000000L;
    if (until.tv_nsec >= 1000000000L) { until.tv_sec++; until.tv_nsec -= 1000000000L; }
    while (!h->sync_done && h->connected)
        if (pthread_cond_timedwait(&h->cv, &h->mu, &until) == ETIMEDOUT) break;
    bool got = h->sync_done && h->sync_ack;
    if (!h->sync_done) h->st.sync_timeouts++;
    if (got) { *ack = h->sync_byte; *write_size = h->sync_write_size; }
    h->sync_pending = false;
    h->sync_done = false;
    pthread_mutex_unlock(&h->mu);
    return got;
}

int netsio_hub_waiting(const netsio_hub_t *h) { return __atomic_load_n(&h->waiting, __ATOMIC_ACQUIRE); }

bool netsio_hub_pop(netsio_hub_t *h, netsio_msg_t *m) {
    pthread_mutex_lock(&h->mu);
    bool got = h->q_count > 0;
    if (got) {
        *m = h->q[h->q_head];
        h->q_head = (h->q_head + 1) % QUEUE_LEN;
        h->q_count--;
        __atomic_store_n(&h->waiting, h->q_count, __ATOMIC_RELEASE);
        if (h->q_count < 2) credit_device(h);   /* AtDevThread: room again, credit the waiting */
    }
    pthread_mutex_unlock(&h->mu);
    return got;
}

void netsio_hub_trace(netsio_hub_t *h, FILE *f) {
    pthread_mutex_lock(&h->mu);
    h->trace = f;
    pthread_mutex_unlock(&h->mu);
}

netsio_stats_t netsio_hub_stats(const netsio_hub_t *h) {
    netsio_hub_t *m = (netsio_hub_t *)h;
    pthread_mutex_lock(&m->mu);
    netsio_stats_t s = h->st;
    pthread_mutex_unlock(&m->mu);
    return s;
}
