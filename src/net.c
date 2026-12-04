#define _DEFAULT_SOURCE                 /* the socket calls, under -std=c99 on Linux */
#include "game.h"
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

/* ---------- two machines on one network ----------
   One player hosts and the other joins. The host runs the whole game; the guest sends its
   controls and gets the state of play back, many times a second, over one TCP connection.
   So the guest can find the game without typing an address, the host also calls out once a
   second on UDP to everyone on the local network. Both ends must be the same build of the
   game: the first thing each sends is a hello that says which form of messages it speaks.

   Two things keep it from lagging. The state is sent packed and small, about 300 bytes, and
   never queued behind an older one: the Game itself is some 3.5 KB, most of it the tile grid
   and the hole timers, and none of that needs to cross. The level's tiles never change, so the
   guest lays them out itself from the level number; of the holes only the open ones go, and the
   turnips go as a bit each; tools on the ground and ladders built go as a short list. And the guest does not wait for the host to show it what its own
   keys did: each time a state arrives it plays the game on from there itself, through the
   controls the host had not yet heard about (net_predict). */

#define GAME_PORT   47810               /* TCP: the game itself */
#define FIND_PORT   47811               /* UDP: hosts announcing themselves */
#define MAGIC       0x31504E54u         /* "TNP1" */
#define VERSION     3                   /* of the packed state below: change it when that changes */
#define BUF_SIZE    (16 * 1024)
#define MAX_FOUND   6
#define HISTORY     64                  /* how many of its own frames a guest can play again */

typedef struct { unsigned magic; int version, inputSize; } Hello;
typedef struct { char ip[16]; double seen; } Found;
typedef struct { unsigned seq; float dt; Input in; } InputMsg;      /* guest to host, once a frame */
/* What goes in front of the state: the last of the guest's frames the host has played, how far
   the host's clock has run ahead of those frames, and the host's own controls. */
typedef struct { unsigned size, ack; float lead; Input hostIn; } SnapHead;

/* The state as sent. Times and fractions are squeezed into one or two bytes each, at steps far
   finer than a frame. After a PackedGame come its diggers, its stoats, its open holes, and the
   tools lying about and pieces of ladder built. */
typedef struct {
    float anim;
    unsigned short t;                   /* 0 to 1 as 0 to 65535 */
    signed char x, y, dx, dy, face;
    unsigned char falling, fallV, run;
} PackedBody;
typedef struct {
    PackedBody b;
    unsigned char digBusy, digWantTime, useWantTime, act, drills, wood;
    signed char digDir, digWant;
} PackedDigger;
typedef struct { PackedBody b; unsigned short trapTime, carry; unsigned char respawn, stuck, flags, spare; } PackedGuard;
typedef struct { unsigned char x, y; unsigned short left; } PackedHole;
typedef struct { unsigned char x, y, kind; } PackedThing;           /* a tool on the ground (ITEM_), or a built piece of ladder */
#define THING_BUILT 255
typedef struct {
    float stateTime, time;
    unsigned rng;
    int score;
    unsigned gold[ROWS];                /* a bit for each tile with a turnip on it */
    unsigned short lap, sfx, numHoles, numThings;
    unsigned char level, lives, goldLeft, revealed, state, why, deadWho, numPlayers, numGuards, spare;
} PackedGame;
#define SNAP_MAX    ((int)(sizeof(SnapHead) + sizeof(PackedGame) + MAX_PLAYERS * sizeof(PackedDigger) \
                           + MAX_GUARDS * sizeof(PackedGuard) + ROWS * COLS * (sizeof(PackedHole) + sizeof(PackedThing))))

struct Net {
    int  listenFd, fd, udpFd;
    bool hosting, ready, dropped;
    bool connecting, failed;            /* a guest's attempt to join: under way, or given up */
    double lastCall, joinAt;
    Found found[MAX_FOUND];
    unsigned seq, ack;                  /* guest: frames sent, and the last one the host has played; host: the last played */
    float lead;                         /* the host's clock less the guest frames it has played */
    float aim, usual;                   /* guest: how far ahead of its own frames it keeps the picture; the usual lead */
    bool  aimKnown;
    unsigned sfxOwed;                   /* host: sounds made since the last state that went out */
    Input hostIn;                       /* guest: the host's controls as last told */
    InputMsg past[HISTORY];             /* guest: its own recent frames */
    int  inLen, outLen;
    unsigned char in[BUF_SIZE], out[BUF_SIZE];
};

static float clampf(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }

static double Now(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec + t.tv_nsec * 1e-9;
}

static void NonBlocking(int fd) { fcntl(fd, F_SETFL, fcntl(fd, F_GETFL, 0) | O_NONBLOCK); }

static Net *NewNet(void) {
    signal(SIGPIPE, SIG_IGN);           /* a vanished peer must not kill the game */
    Net *n = calloc(1, sizeof *n);
    if (n) n->listenFd = n->fd = n->udpFd = -1;
    return n;
}

static void Drop(Net *n) {
    if (n->fd >= 0) close(n->fd);
    n->fd = -1;
    n->dropped = n->ready;              /* only a game that had started counts as lost */
    n->ready = false;
    n->inLen = n->outLen = 0;
}

static void Queue(Net *n, const void *data, int size) {
    if (n->fd < 0 || n->outLen + size > BUF_SIZE) return;
    memcpy(n->out + n->outLen, data, size);
    n->outLen += size;
}

static void Greet(Net *n) {
    int one = 1;
    NonBlocking(n->fd);
    int room = 8 * 1024;                /* a short queue in the system, so a slow line shows up here and stale states get skipped */
    setsockopt(n->fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);      /* send small messages at once */
    setsockopt(n->fd, SOL_SOCKET, SO_SNDBUF, &room, sizeof room);
    n->seq = n->ack = n->sfxOwed = 0;
    n->lead = 0;
    n->aimKnown = false;
    Hello h = { MAGIC, VERSION, (int)sizeof(InputMsg) };
    Queue(n, &h, sizeof h);
}

/* Move whatever the sockets will take: send what is queued, read what has arrived. */
static void Pump(Net *n) {
    if (n->fd < 0) return;
    while (n->outLen > 0) {
        ssize_t k = send(n->fd, n->out, n->outLen, 0);
        if (k > 0) { memmove(n->out, n->out + k, n->outLen - k); n->outLen -= (int)k; }
        else if (k < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR)) break;
        else { Drop(n); return; }
    }
    while (n->inLen < BUF_SIZE) {
        ssize_t k = recv(n->fd, n->in + n->inLen, BUF_SIZE - n->inLen, 0);
        if (k > 0) n->inLen += (int)k;
        else if (k < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR)) break;
        else { Drop(n); return; }       /* closed at the other end, or broken */
    }
    if (!n->ready && n->inLen >= (int)sizeof(Hello)) {
        Hello h;
        memcpy(&h, n->in, sizeof h);
        if (h.magic != MAGIC || h.version != VERSION || h.inputSize != (int)sizeof(InputMsg)) { Drop(n); return; }
        n->inLen -= sizeof h;
        memmove(n->in, n->in + sizeof h, n->inLen);
        n->ready = true;
    }
}

/* ---------- hosting ---------- */
Net *net_host(void) {
    Net *n = NewNet();
    if (!n) return NULL;
    n->hosting = true;
    int one = 1;
    struct sockaddr_in a = { 0 };
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(INADDR_ANY);
    a.sin_port = htons(GAME_PORT);
    n->listenFd = socket(AF_INET, SOCK_STREAM, 0);
    setsockopt(n->listenFd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    if (n->listenFd < 0 || bind(n->listenFd, (struct sockaddr *)&a, sizeof a) < 0 || listen(n->listenFd, 1) < 0) {
        net_close(n);
        return NULL;
    }
    NonBlocking(n->listenFd);
    n->udpFd = socket(AF_INET, SOCK_DGRAM, 0);
    if (n->udpFd >= 0) setsockopt(n->udpFd, SOL_SOCKET, SO_BROADCAST, &one, sizeof one);
    return n;
}

/* Call out on every network this machine is on, and on the machine itself. */
static void CallOut(Net *n) {
    unsigned magic = MAGIC;
    struct sockaddr_in to = { 0 };
    to.sin_family = AF_INET;
    to.sin_port = htons(FIND_PORT);
    to.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    sendto(n->udpFd, &magic, sizeof magic, 0, (struct sockaddr *)&to, sizeof to);
    struct ifaddrs *list = NULL;
    if (getifaddrs(&list) != 0) return;
    for (struct ifaddrs *i = list; i; i = i->ifa_next) {
        if (!i->ifa_addr || i->ifa_addr->sa_family != AF_INET || !(i->ifa_flags & IFF_BROADCAST) || !i->ifa_broadaddr) continue;
        to.sin_addr = ((struct sockaddr_in *)i->ifa_broadaddr)->sin_addr;
        sendto(n->udpFd, &magic, sizeof magic, 0, (struct sockaddr *)&to, sizeof to);
    }
    freeifaddrs(list);
}

/* ---------- joining ---------- */
Net *net_guest(void) {
    Net *n = NewNet();
    if (!n) return NULL;
    int one = 1;
    struct sockaddr_in a = { 0 };
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(INADDR_ANY);
    a.sin_port = htons(FIND_PORT);
    n->udpFd = socket(AF_INET, SOCK_DGRAM, 0);
    setsockopt(n->udpFd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
#ifdef SO_REUSEPORT
    setsockopt(n->udpFd, SOL_SOCKET, SO_REUSEPORT, &one, sizeof one);
#endif
    if (n->udpFd >= 0 && bind(n->udpFd, (struct sockaddr *)&a, sizeof a) == 0) NonBlocking(n->udpFd);
    else if (n->udpFd >= 0) { close(n->udpFd); n->udpFd = -1; }         /* no listening for hosts; typing an address still works */
    return n;
}

/* The hosts heard from in the last few seconds, most recent list of addresses in `ips`. */
int net_found(Net *n, char ips[][16], int max) {
    int count = 0;
    double now = Now();
    for (int i = 0; i < MAX_FOUND; i++)
        if (n->found[i].ip[0] && now - n->found[i].seen < 3.5 && count < max) strcpy(ips[count++], n->found[i].ip);
    return count;
}

static void Listen(Net *n) {
    for (;;) {
        unsigned magic = 0;
        struct sockaddr_in from;
        socklen_t len = sizeof from;
        if (recvfrom(n->udpFd, &magic, sizeof magic, 0, (struct sockaddr *)&from, &len) != sizeof magic) break;
        if (magic != MAGIC) continue;
        char ip[16];
        inet_ntop(AF_INET, &from.sin_addr, ip, sizeof ip);
        int slot = -1;
        double now = Now();
        for (int i = 0; i < MAX_FOUND; i++) {
            if (strcmp(n->found[i].ip, ip) == 0) { slot = i; break; }
            if (slot < 0 && (!n->found[i].ip[0] || now - n->found[i].seen > 3.5)) slot = i;
        }
        if (slot < 0) continue;
        strcpy(n->found[slot].ip, ip);
        n->found[slot].seen = now;
    }
}

/* Start connecting to a host. The game is on once net_ready says so; net_failed says it did not work. */
bool net_join(Net *n, const char *ip) {
    n->failed = true;
    struct sockaddr_in a = { 0 };
    a.sin_family = AF_INET;
    a.sin_port = htons(GAME_PORT);
    if (inet_pton(AF_INET, ip, &a.sin_addr) != 1) return false;
    if (n->fd >= 0) close(n->fd);
    n->fd = socket(AF_INET, SOCK_STREAM, 0);
    if (n->fd < 0) return false;
    n->ready = n->dropped = false;
    n->inLen = n->outLen = 0;
    NonBlocking(n->fd);
    if (connect(n->fd, (struct sockaddr *)&a, sizeof a) < 0 && errno != EINPROGRESS) { Drop(n); return false; }
    n->connecting = true;
    n->failed = false;
    n->joinAt = Now();
    return true;
}

/* See how a guest's attempt to join is getting on; it is given three seconds. */
static void Joining(Net *n) {
    if (n->connecting) {
        struct pollfd p = { n->fd, POLLOUT, 0 };
        int err = 0;
        socklen_t len = sizeof err;
        if (poll(&p, 1, 0) > 0) {
            if (getsockopt(n->fd, SOL_SOCKET, SO_ERROR, &err, &len) < 0 || err != 0) { Drop(n); n->failed = true; }
            else Greet(n);
            n->connecting = false;
        }
    }
    if (n->fd >= 0 && !n->ready && Now() - n->joinAt > 3) { Drop(n); n->connecting = false; n->failed = true; }
    else if (n->fd < 0 && n->joinAt > 0 && !n->ready && !n->dropped) n->failed = true;      /* refused the hello */
}

/* ---------- both ends ---------- */
/* Once a frame: take a caller, announce the game, look for hosts, and move the data. */
void net_poll(Net *n) {
    if (n->hosting) {
        if (n->fd < 0 && n->listenFd >= 0) {
            n->fd = accept(n->listenFd, NULL, NULL);
            if (n->fd >= 0) { n->dropped = false; Greet(n); }
        }
        if (n->fd < 0 && n->udpFd >= 0 && Now() - n->lastCall > 1) { n->lastCall = Now(); CallOut(n); }
    } else {
        if (n->udpFd >= 0 && n->fd < 0) Listen(n);
        if (!n->ready) Joining(n);
    }
    if (!n->connecting) Pump(n);
}

bool net_ready(const Net *n) { return n->ready; }
bool net_failed(const Net *n) { return n->failed; }
bool net_joining(const Net *n) { return !n->hosting && n->fd >= 0 && !n->ready; }
bool net_dropped(const Net *n) { return n->dropped; }

/* Queue a message. A `fresh` one is only worth sending if the last has gone: when the line is
   backed up it is skipped, and the next will be newer anyway. */
static bool Send(Net *n, const void *data, int size, bool fresh) {
    if (!n->ready || (fresh && n->outLen > 0) || n->outLen + size > BUF_SIZE) return false;
    Queue(n, data, size);
    Pump(n);
    return true;
}

static void Eat(Net *n, int size) {
    n->inLen -= size;
    memmove(n->in, n->in + size, n->inLen);
}

/* ---------- the guest's controls ---------- */
/* The guest's side of a frame: send the controls, and remember them to play again later. */
void net_send_input(Net *n, const Input *in, float dt) {
    InputMsg m = { ++n->seq, dt, *in };
    n->past[m.seq % HISTORY] = m;
    Send(n, &m, sizeof m, false);
}

/* The host's side of a frame of `dt` seconds: the guest's controls. Held keys take their latest
   value; keys that act once when pressed are kept if any message since last time had them. */
void net_recv_input(Net *n, Input *in, float dt) {
    InputMsg got;
    in->digL = in->digR = in->use = in->giveUp = false;
    n->lead += dt;
    while (n->ready && n->inLen >= (int)sizeof got) {
        memcpy(&got, n->in, sizeof got);
        Eat(n, sizeof got);
        got.in.digL |= in->digL;
        got.in.digR |= in->digR;
        got.in.use |= in->use;
        got.in.giveUp |= in->giveUp;
        *in = got.in;
        n->ack = got.seq;
        n->lead -= clampf(got.dt, 0, 0.05f);
    }
    if (fabsf(n->lead) > 1) n->lead = 0;                         /* one side stood still for a while */
}

/* ---------- the state of play, host to guest ---------- */
/* A time or a fraction as a whole number of steps; anything still running never packs to 0. */
static unsigned Steps(float v, float perUnit, unsigned max) {
    if (v <= 0) return 0;
    float k = v * perUnit + 0.5f;
    return k < 1 ? 1 : k > max ? max : (unsigned)k;
}

static PackedBody PackBody(const Body *b) {
    PackedBody p = { b->anim, (unsigned short)Steps(b->t, 65535, 65535), (signed char)b->x, (signed char)b->y, (signed char)b->dx,
                     (signed char)b->dy, (signed char)b->face, b->falling, (unsigned char)Steps(b->fallV, 25, 255), (unsigned char)Steps(b->run, 255, 255) };
    return p;
}

static void UnpackBody(Body *b, const PackedBody *p) {
    *b = (Body){ p->x, p->y, p->dx, p->dy, p->t / 65535.0f, p->face, p->falling != 0, p->fallV / 25.0f, p->anim, p->run / 255.0f };
}

/* `mine` is what the host's own digger is doing, for the guest to carry on with. Returns the
   bytes sent, or 0 when the last state has not gone yet and this one was skipped. */
int net_send_state(Net *n, const Game *g, const Input *mine) {
    static unsigned char buf[SNAP_MAX];
    n->sfxOwed |= (unsigned)g->sfx;
    if (!n->ready || n->outLen > 0) return 0;                   /* not worth packing: it would be skipped */
    unsigned char *p = buf + sizeof(SnapHead);
    PackedGame k = { g->stateTime, g->time, g->rng, g->score, { 0 }, (unsigned short)g->lap, (unsigned short)n->sfxOwed, 0, 0,
                     (unsigned char)g->level, (unsigned char)(g->lives > 255 ? 255 : g->lives), (unsigned char)g->goldLeft, g->revealed,
                     (unsigned char)g->state, (unsigned char)g->why, (unsigned char)g->deadWho, (unsigned char)g->numPlayers,
                     (unsigned char)g->numGuards, 0 };
    unsigned char *game = p;                                    /* filled in once the holes are counted */
    p += sizeof k;
    for (int i = 0; i < g->numPlayers; i++, p += sizeof(PackedDigger)) {
        const Digger *d = &g->players[i];
        PackedDigger q = { PackBody(&d->b), (unsigned char)Steps(d->digBusy, 250, 255), (unsigned char)Steps(d->digWantTime, 500, 255),
                           (unsigned char)Steps(d->useWantTime, 500, 255), (unsigned char)d->act, (unsigned char)(d->drills > 255 ? 255 : d->drills),
                           (unsigned char)(d->wood > 255 ? 255 : d->wood), (signed char)d->digDir, (signed char)d->digWant };
        memcpy(p, &q, sizeof q);
    }
    for (int i = 0; i < g->numGuards; i++, p += sizeof(PackedGuard)) {
        const Guard *gd = &g->guards[i];
        PackedGuard q = { PackBody(&gd->b), (unsigned short)Steps(gd->trapTime, 10000, 65535), (unsigned short)Steps(gd->carry, 4000, 65535),
                          (unsigned char)Steps(gd->respawn, 200, 255), (unsigned char)Steps(gd->stuck, 200, 255),
                          (unsigned char)((gd->trapped ? 1 : 0) | (gd->hasGold ? 2 : 0)), 0 };
        memcpy(p, &q, sizeof q);
    }
    for (int y = 0; y < ROWS; y++)
        for (int x = 0; x < COLS; x++) {
            if (g->gold[y][x]) k.gold[y] |= 1u << x;
            if (g->hole[y][x] <= 0) continue;
            PackedHole q = { (unsigned char)x, (unsigned char)y, (unsigned short)Steps(g->hole[y][x], 7000, 65535) };
            memcpy(p, &q, sizeof q);
            p += sizeof q;
            k.numHoles++;
        }
    for (int y = 0; y < ROWS; y++)
        for (int x = 0; x < COLS; x++)
            for (int built = 0; built < 2; built++) {
                if (built ? !g->built[y][x] : !g->item[y][x]) continue;
                PackedThing q = { (unsigned char)x, (unsigned char)y, built ? THING_BUILT : g->item[y][x] };
                memcpy(p, &q, sizeof q);
                p += sizeof q;
                k.numThings++;
            }
    memcpy(game, &k, sizeof k);
    SnapHead h = { (unsigned)(p - buf), n->ack, n->lead, *mine };
    h.hostIn.digL = h.hostIn.digR = h.hostIn.use = h.hostIn.giveUp = false;    /* a key press is not something to carry on with */
    memcpy(buf, &h, sizeof h);
    if (!Send(n, buf, (int)h.size, true)) return 0;
    n->sfxOwed = 0;
    return (int)h.size;
}

static void Unpack(Net *n, Game *g, const unsigned char *p, const SnapHead *h) {
    const unsigned char *end = p - sizeof *h + h->size;
    PackedGame k;
    if (end - p < (int)sizeof k) return;
    memcpy(&k, p, sizeof k);
    p += sizeof k;
    if (k.level >= NUM_LEVELS || k.numPlayers < 1 || k.numPlayers > MAX_PLAYERS || k.numGuards > MAX_GUARDS) return;
    if (end - p < (int)(k.numPlayers * sizeof(PackedDigger) + k.numGuards * sizeof(PackedGuard) + k.numHoles * sizeof(PackedHole) +
                        k.numThings * sizeof(PackedThing))) return;
    /* the tiles are not sent: a level's are the same at both ends, and never change while it is played */
    if (g->level != k.level) { g->level = k.level; game_load(g, LEVELS[g->level].rows); }
    g->stateTime = k.stateTime;
    g->time = k.time;
    g->rng = k.rng;
    g->score = k.score;
    g->lap = k.lap;
    g->sfx = k.sfx;
    g->lives = k.lives;
    g->goldLeft = k.goldLeft;
    g->revealed = k.revealed != 0;
    g->state = k.state;
    g->why = k.why;
    g->deadWho = k.deadWho;
    g->numPlayers = k.numPlayers;
    g->numGuards = k.numGuards;
    memset(g->players, 0, sizeof g->players);
    for (int i = 0; i < k.numPlayers; i++, p += sizeof(PackedDigger)) {
        PackedDigger q;
        memcpy(&q, p, sizeof q);
        Digger *d = &g->players[i];
        UnpackBody(&d->b, &q.b);
        d->digBusy = q.digBusy / 250.0f;
        d->digWantTime = q.digWantTime / 500.0f;
        d->useWantTime = q.useWantTime / 500.0f;
        d->act = q.act;
        d->drills = q.drills;
        d->wood = q.wood;
        d->digDir = q.digDir;
        d->digWant = q.digWant;
    }
    memset(g->guards, 0, sizeof g->guards);
    for (int i = 0; i < k.numGuards; i++, p += sizeof(PackedGuard)) {
        PackedGuard q;
        memcpy(&q, p, sizeof q);
        Guard *gd = &g->guards[i];
        UnpackBody(&gd->b, &q.b);
        gd->trapTime = q.trapTime / 10000.0f;
        gd->carry = q.carry / 4000.0f;
        gd->respawn = q.respawn / 200.0f;
        gd->stuck = q.stuck / 200.0f;
        gd->trapped = q.flags & 1;
        gd->hasGold = (q.flags & 2) != 0;
    }
    for (int y = 0; y < ROWS; y++)
        for (int x = 0; x < COLS; x++) g->gold[y][x] = k.gold[y] >> x & 1;
    memset(g->hole, 0, sizeof g->hole);
    for (int i = 0; i < k.numHoles; i++, p += sizeof(PackedHole)) {
        PackedHole q;
        memcpy(&q, p, sizeof q);
        if (q.x < COLS && q.y < ROWS) g->hole[q.y][q.x] = q.left / 7000.0f;
    }
    memset(g->item, 0, sizeof g->item);
    memset(g->built, 0, sizeof g->built);
    for (int i = 0; i < k.numThings; i++, p += sizeof(PackedThing)) {
        PackedThing q;
        memcpy(&q, p, sizeof q);
        if (q.x >= COLS || q.y >= ROWS) continue;
        if (q.kind == THING_BUILT) g->built[q.y][q.x] = true;
        else g->item[q.y][q.x] = q.kind;
    }
    n->ack = h->ack;
    n->hostIn = h->hostIn;
    n->lead = h->lead;
}

/* The guest keeps the newest state and all the sounds asked for. True if one came. */
bool net_recv_state(Net *n, Game *g) {
    int sfx = g->sfx;
    bool any = false;
    SnapHead h;
    while (n->ready && n->inLen >= (int)sizeof h) {
        memcpy(&h, n->in, sizeof h);
        if (h.size < sizeof h || h.size > SNAP_MAX) { Drop(n); break; }
        if (n->inLen < (int)h.size) break;
        Unpack(n, g, n->in + sizeof h, &h);
        Eat(n, (int)h.size);
        sfx |= g->sfx;
        any = true;
    }
    g->sfx = sfx;
    return any;
}

/* The state the guest has is a moment old, and older still by the time the host hears what the
   guest is doing now. So the guest plays the game on itself, as the host will: from a state just
   in, through the frames of its own the host had not played yet; with nothing new in, through
   the latest frame alone. `fresh` is whether a state came this frame.
   States and controls cross in ones, twos and none, so counting frames alone would have the
   guest's picture lurch a frame back and forth. Instead it is held a steady time ahead of the
   controls sent. The host says how far its clock has run past the guest frames it has played:
   the usual figure is where the picture is aimed, so that the guest sees its controls take
   hold at once, and that figure less the time still unplayed is how far this state is ahead of
   the guest. Each state is played on to the aim, and one already past it moves the aim out. */
void net_predict(Net *n, Game *g, bool fresh) {
    if (g->state == ST_OVER || n->seq == 0) return;
    int sfx = g->sfx;
    unsigned from = fresh ? n->ack + 1 : n->seq;
    if (n->seq - n->ack > HISTORY / 2) from = n->seq;            /* far behind: no use guessing that far */
    float skip = 0;                     /* time at the start of those frames not to play; under zero, more to play after them */
    if (fresh) {
        float unplayed = 0;
        for (unsigned s = from; (int)(n->seq - s) >= 0; s++) unplayed += clampf(n->past[s % HISTORY].dt, 0, 0.05f);
        float ahead = n->lead - unplayed;
        if (!n->aimKnown || fabsf(n->lead - n->usual) > 0.25f) n->aim = n->usual = n->lead;
        n->aimKnown = true;
        n->usual += (n->lead - n->usual) * 0.03f;
        n->aim -= (n->aim - n->usual) * 0.003f;                 /* ease back once the line has settled */
        if (ahead > n->aim) n->aim = ahead;
        skip = unplayed - (n->aim - ahead);
    }
    Input ins[MAX_PLAYERS] = { n->hostIn, n->past[n->seq % HISTORY].in };
    for (unsigned s = from; (int)(n->seq - s) >= 0; s++) {
        const InputMsg *m = &n->past[s % HISTORY];
        float dt = clampf(m->dt, 0, 0.05f), cut = clampf(skip, 0, dt);
        skip -= cut;
        ins[1] = m->in;
        if (dt > cut) game_update(g, ins, dt - cut);
    }
    ins[1].digL = ins[1].digR = ins[1].use = ins[1].giveUp = false;
    for (; skip < -0.0005f; skip += 0.02f) game_update(g, ins, fminf(-skip, 0.02f));     /* further, on the same controls */
    g->sfx = sfx;                       /* the sounds are the host's to call */
}

void net_close(Net *n) {
    if (!n) return;
    if (n->fd >= 0) close(n->fd);
    if (n->listenFd >= 0) close(n->listenFd);
    if (n->udpFd >= 0) close(n->udpFd);
    free(n);
}

/* This machine's address on the local network, for the host to read out to the other player. */
const char *net_local_ip(void) {
    static char ip[16];
    strcpy(ip, "unknown");
    struct ifaddrs *list = NULL;
    if (getifaddrs(&list) != 0) return ip;
    for (struct ifaddrs *i = list; i; i = i->ifa_next) {
        if (!i->ifa_addr || i->ifa_addr->sa_family != AF_INET || (i->ifa_flags & IFF_LOOPBACK) || !(i->ifa_flags & IFF_UP)) continue;
        inet_ntop(AF_INET, &((struct sockaddr_in *)i->ifa_addr)->sin_addr, ip, sizeof ip);
        break;
    }
    freeifaddrs(list);
    return ip;
}
