#include "game.h"
#include <math.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

/* ---------- headless rules test: ./tunnels --selftest ----------
   Runs the rules with no window and checks the ones that are easy to break, and that every
   level can be finished. */

static Game g;
static int fails;
#define DT (1 / 60.0f)
#define CHECK(cond, ...) do { if (!(cond)) { fails++; printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); } } while (0)

static void Step(Input in) {
    Input ins[MAX_PLAYERS] = { in };
    game_update(&g, ins, DT);
}
static void Run(Input in, float secs) {
    for (int f = 0; f < (int)(secs * 60); f++) Step(in);
}
static const Input NONE = { 0 };
static const Input LEFT = { .dx = -1 }, RIGHT = { .dx = 1 }, DOWN = { .dy = 1 };
static const Input DIG_L = { .digL = true }, DIG_R = { .digR = true };

/* An empty level with a rock bottom, already in play, the digger at (x, y). */
static void Blank(int x, int y) {
    memset(&g, 0, sizeof g);
    g.lives = START_LIVES;
    g.state = ST_PLAY;
    g.numPlayers = 1;
    g.rng = 1;
    g.players[0].b.x = x;
    g.players[0].b.y = y;
    g.players[0].b.face = 1;
    for (int c = 0; c < COLS; c++) g.tile[ROWS - 1][c] = T_ROCK;
}
static void Floor(int row, int type) {
    for (int c = 0; c < COLS; c++) g.tile[row][c] = (unsigned char)type;
}
static Guard *AddGuard(int x, int y) {
    Guard *gd = &g.guards[g.numGuards++];
    gd->b.x = x;
    gd->b.y = y;
    gd->b.face = 1;
    return gd;
}

/* ---------- can each level be finished? ----------
   Timing and stoats are left out: this only asks whether the tiles allow it. Every turnip must be
   reachable from the start and the start from every turnip (so no order of collecting them can
   strand the digger), and the way out must be reachable once it shows. Digging counts only as
   dropping through a single layer of earth. */
static void Reach(int sx, int sy, bool seen[ROWS][COLS]) {
    static short queue[ROWS * COLS][2];
    int head = 0, tail = 0;
    memset(seen, 0, sizeof(bool) * ROWS * COLS);
    seen[sy][sx] = true;
    queue[tail][0] = (short)sx;
    queue[tail++][1] = (short)sy;
    while (head < tail) {
        int x = queue[head][0], y = queue[head++][1];
        int out[6][2], n = 0;
        if (g.tile[y][x] == T_EARTH) {                      /* standing in a hole we dug: only down, if it is open */
            int below = game_tile(&g, x, y + 1, true);
            if (below != T_EARTH && below != T_ROCK) { out[0][0] = 0; out[0][1] = 1; n = 1; }
        } else {
            n = game_moves(&g, x, y, true, out);
            if (game_supported(&g, x, y, true, NULL))
                for (int s = -1; s <= 1; s += 2) {
                    int tx = x + s;
                    if (tx < 0 || tx >= COLS || y + 1 >= ROWS) continue;
                    if (g.tile[y + 1][tx] == T_EARTH && game_tile(&g, tx, y, true) == T_EMPTY) { out[n][0] = s; out[n][1] = 1; n++; }
                }
        }
        for (int i = 0; i < n; i++) {
            int nx = x + out[i][0], ny = y + out[i][1];
            if (nx < 0 || nx >= COLS || ny < 0 || ny >= ROWS || seen[ny][nx]) continue;
            seen[ny][nx] = true;
            queue[tail][0] = (short)nx;
            queue[tail++][1] = (short)ny;
        }
    }
}

static void TestLevels(void) {
    for (int l = 0; l < NUM_LEVELS; l++) {
        const Level *lv = &LEVELS[l];
        int players = 0, guards = 0, golds = 0;
        bool ok = true;
        for (int y = 0; y < ROWS; y++) {
            if (strlen(lv->rows[y]) != COLS) { CHECK(false, "level %d row %d is %d wide, not %d", l + 1, y, (int)strlen(lv->rows[y]), COLS); ok = false; continue; }
            for (int x = 0; x < COLS; x++) {
                char c = lv->rows[y][x];
                CHECK(strchr(".#@H-^$PGDW", c) != NULL, "level %d has an unknown tile '%c'", l + 1, c);
                players += c == 'P';
                guards += c == 'G';
                golds += c == '$';
            }
        }
        if (!ok) continue;
        CHECK(players == 1, "level %d has %d diggers", l + 1, players);
        CHECK(guards >= 1 && guards <= MAX_GUARDS, "level %d has %d stoats", l + 1, guards);
        CHECK(golds >= 1, "level %d has no turnips", l + 1);

        game_new(&g, l, 1);
        int sx = g.players[0].b.x, sy = g.players[0].b.y;
        static bool fromStart[ROWS][COLS], fromGold[ROWS][COLS];
        Reach(sx, sy, fromStart);
        for (int y = 0; y < ROWS; y++)
            for (int x = 0; x < COLS; x++) {
                if (g.item[y][x]) CHECK(fromStart[y][x], "level %d: the tool at %d,%d cannot be reached", l + 1, x, y);
                if (!g.gold[y][x]) continue;
                CHECK(fromStart[y][x], "level %d: the turnip at %d,%d cannot be reached", l + 1, x, y);
                Reach(x, y, fromGold);
                CHECK(fromGold[sy][sx], "level %d: no way back from the turnip at %d,%d", l + 1, x, y);
            }
        g.revealed = true;
        Reach(sx, sy, fromStart);
        bool out = false;
        for (int x = 0; x < COLS; x++) out |= fromStart[0][x] && game_tile(&g, x, 0, false) == T_ROOT;
        CHECK(out, "level %d: the way out cannot be reached", l + 1);
    }
}

/* ---------- the rules ---------- */

static void TestFalling(void) {
    Blank(5, 5);
    Run(RIGHT, 2);                      /* holding right all the way down must not steer the fall */
    CHECK(g.players[0].b.x >= 5 && g.players[0].b.y == 14, "a fall from 5,5 ended at %d,%d", g.players[0].b.x, g.players[0].b.y);
    Blank(5, 5);
    Run(NONE, 0.5f);
    CHECK(g.players[0].b.x == 5, "the digger drifted to column %d while falling", g.players[0].b.x);
    CHECK(g.state == ST_PLAY, "a long fall hurt the digger");
}

static void TestDigging(void) {
    Blank(5, 9);
    Floor(10, T_EARTH);
    Floor(11, T_EARTH);
    g.tile[10][6] = T_ROCK;
    Step(DIG_L);
    CHECK(g.hole[10][4] > 0, "digging left made no hole");
    Run(NONE, 0.5f);
    Step(DIG_R);
    CHECK(g.hole[10][6] == 0, "rock was dug");
    CHECK(g.hole[10][5] == 0, "the digger dug straight down");
    Run(NONE, HOLE_TIME);
    CHECK(g.hole[10][4] == 0, "the hole never filled in");
    CHECK(g.state == ST_PLAY, "the digger died standing beside its own hole");

    Blank(5, 9);                        /* earth with something on it cannot be dug */
    Floor(10, T_EARTH);
    g.tile[9][4] = T_ROOT;
    g.tile[9][6] = T_VINE;
    Step(DIG_L);
    Run(NONE, 0.5f);
    Step(DIG_R);
    CHECK(g.hole[10][4] == 0 && g.hole[10][6] == 0, "earth under a root or a vine was dug");

    Blank(5, 9);                        /* still in the hole when it closes: buried */
    Floor(10, T_EARTH);
    Floor(11, T_EARTH);
    Step(DIG_L);
    Run(LEFT, 1);
    CHECK(g.players[0].b.x == 4 && g.players[0].b.y == 10, "the digger did not drop into its hole (at %d,%d)", g.players[0].b.x, g.players[0].b.y);
    Run(LEFT, HOLE_TIME);
    CHECK(g.state == ST_DEAD || g.lives == START_LIVES - 1, "the digger outlived a closing hole");

    Blank(5, 9);                        /* one layer of earth: dig, step in and drop through */
    Floor(10, T_EARTH);
    Step(DIG_R);
    Run(RIGHT, 0.6f);
    Run(NONE, 1);
    CHECK(g.players[0].b.y == 14, "the digger did not drop through a dug floor (row %d)", g.players[0].b.y);
}

static void TestVineAndEarth(void) {
    Blank(5, 5);
    for (int c = 5; c <= 9; c++) g.tile[5][c] = T_VINE;
    Run(NONE, 1);
    CHECK(g.players[0].b.y == 5, "the digger fell off a vine");
    Run(RIGHT, 0.3f);
    Run(NONE, 0.3f);
    CHECK(g.players[0].b.x > 5 && g.players[0].b.y == 5, "the digger did not swing along the vine (at %d,%d)", g.players[0].b.x, g.players[0].b.y);
    Step(DOWN);
    Run(NONE, 2);
    CHECK(g.players[0].b.y == 14, "pressing down did not let go of the vine");

    Blank(5, 9);                        /* earth is always what it looks like: nothing falls through it */
    Floor(10, T_EARTH);
    Run(RIGHT, 2);
    CHECK(g.players[0].b.y == 9, "the digger fell through sound earth");
}

static void TestWayOut(void) {
    Blank(12, 14);
    g.gold[14][7] = true;
    g.goldLeft = 1;
    for (int r = 0; r < ROWS - 1; r++) g.tile[r][10] = T_HIDDEN;
    Input upLeft = { .dx = -1, .dy = -1 }, upRight = { .dx = 1, .dy = -1 };
    Run(upLeft, 1.5f);
    CHECK(g.players[0].b.y == 14, "the way out could be climbed before it showed");
    CHECK(g.revealed && g.goldLeft == 0 && g.score == 100, "the last turnip did not reveal the way out");
    for (int f = 0; f < 60 * 8 && g.state == ST_PLAY; f++) Step(upRight);
    CHECK(g.state == ST_CLEAR, "climbing out of the top did not finish the level");
    CHECK(g.lives == START_LIVES + 1 && g.score == 1100, "no extra life or bonus for the level (lives %d, score %d)", g.lives, g.score);
    Run(NONE, 3);
    CHECK(g.level == 1 && g.state == ST_READY, "the next level did not start");
}

static void TestStoats(void) {
    /* a stoat walks into a hole, gets stuck, drops its turnip, and makes a bridge */
    Blank(10, 9);
    Floor(10, T_EARTH);
    Floor(11, T_EARTH);
    Guard *gd = AddGuard(3, 9);
    gd->hasGold = true;
    gd->carry = 100;
    g.goldLeft = 1;
    Step(DIG_L);
    for (int f = 0; f < 60 * 4 && !gd->trapped; f++) Step(NONE);
    CHECK(gd->trapped && gd->b.x == 9 && gd->b.y == 10, "the stoat did not get stuck in the hole");
    CHECK(g.gold[9][9] && !gd->hasGold, "the trapped stoat kept its turnip");
    Run(LEFT, 0.6f);
    CHECK(g.state == ST_PLAY && g.players[0].b.y == 9 && g.players[0].b.x <= 8, "the digger could not cross on the stoat's head (at %d,%d)", g.players[0].b.x, g.players[0].b.y);
    CHECK(g.goldLeft == 0, "the dropped turnip was not picked up on the way across");

    /* left alone it climbs out before the hole closes */
    Blank(10, 9);
    Floor(10, T_EARTH);
    Floor(11, T_EARTH);
    gd = AddGuard(3, 9);
    Step(DIG_L);
    Run(RIGHT, 3.2f);
    CHECK(gd->trapped, "the stoat is not in the hole");
    Run(NONE, TRAP_TIME);
    CHECK(!gd->trapped && gd->b.y == 9 && g.state == ST_PLAY, "the stoat did not climb out");

    /* falling in late, it is buried and comes back at the top */
    Blank(25, 9);
    Floor(10, T_EARTH);
    Floor(11, T_EARTH);
    gd = AddGuard(6, 9);
    Step(DIG_L);
    Run(NONE, HOLE_TIME - 0.5f);
    CHECK(gd->trapped, "the stoat is not in the hole yet");
    Run(NONE, 0.7f);
    CHECK(!gd->trapped && gd->b.y <= 3 && gd->respawn > 0, "the buried stoat did not come back at the top (row %d)", gd->b.y);
    CHECK(g.score == 150, "trapping and burying a stoat scored %d", g.score);

    /* and its touch is the end */
    Blank(10, 14);
    AddGuard(4, 14);
    Run(NONE, 3);
    CHECK(g.state == ST_DEAD, "a stoat reached the digger and nothing happened");
}

static void TestLives(void) {
    Blank(5, 14);
    Step((Input){ .giveUp = true });
    CHECK(g.state == ST_DEAD, "giving up did nothing");
    Run(NONE, 2);
    CHECK(g.lives == START_LIVES - 1 && g.state == ST_READY, "giving up did not cost a life and restart the level");
    Step(RIGHT);
    CHECK(g.state == ST_PLAY, "the level did not start on the first key");

    Blank(5, 14);
    g.lives = 1;
    Step((Input){ .giveUp = true });
    Run(NONE, 2);
    CHECK(g.state == ST_OVER, "the game went on with no lives left");
}

/* Let the stoats loose on every level with the digger standing still: nothing may crash or leave the grid. */
static void TestSoak(void) {
    for (int l = 0; l < NUM_LEVELS; l++) {
        game_new(&g, l, 1);
        for (int f = 0; f < 60 * 120; f++) {
            Input in = { 0 };
            in.dx = (f / 90) % 3 - 1;
            in.dy = (f / 70) % 3 - 1;
            in.digL = f % 150 == 0;
            in.digR = f % 150 == 75;
            Step(in);
            if (g.state == ST_OVER) break;
            for (int i = 0; i < g.numGuards; i++) {
                const Body *b = &g.guards[i].b;
                if (b->x < 0 || b->x >= COLS || b->y < 0 || b->y >= ROWS) { CHECK(false, "level %d: a stoat left the grid at %d,%d", l + 1, b->x, b->y); return; }
            }
            const Body *p = &g.players[0].b;
            if (p->x < 0 || p->x >= COLS || p->y < -1 || p->y >= ROWS) { CHECK(false, "level %d: the digger left the grid at %d,%d", l + 1, p->x, p->y); return; }
        }
    }
}

/* ---------- tools ---------- */

static void TestTools(void) {
    const Input USE = { .use = true };
    Digger *d = &g.players[0];

    Blank(5, 13);                       /* rock gives way to a drill and to nothing else; the hole is like any other */
    Floor(14, T_ROCK);
    g.item[13][7] = ITEM_DRILL;
    Step(DIG_R);
    CHECK(g.hole[14][6] == 0, "rock was dug without a drill");
    Run(RIGHT, 0.6f);
    Run(NONE, 0.3f);
    CHECK(d->drills == DRILL_HOLES && g.item[13][7] == ITEM_NONE, "walking over the drill did not pick it up (holes %d)", d->drills);
    int x = d->b.x;
    Step(DIG_R);
    CHECK(g.hole[14][x + 1] > 0 && d->drills == DRILL_HOLES - 1 && d->act == ACT_DRILL, "the drill made no hole in the rock");
    Run(RIGHT, 0.5f);
    CHECK(d->b.x == x, "the digger walked off before the drilling was done");
    Run(RIGHT, DRILL_TIME);
    Run(NONE, 0.5f);
    CHECK(d->b.x == x + 1 && d->b.y == 14, "the digger did not drop into the drilled hole (at %d,%d)", d->b.x, d->b.y);
    Run(NONE, HOLE_TIME);
    CHECK(g.hole[14][x + 1] == 0 && (g.state == ST_DEAD || g.lives == START_LIVES - 1), "the drilled hole should close, and bury whoever is in it");

    Blank(5, 13);                       /* the drill wears out */
    Floor(14, T_ROCK);
    d->drills = 1;
    Step(DIG_L);
    Run(NONE, DRILL_TIME + 0.1f);
    Step(DIG_R);
    CHECK(g.hole[14][4] > 0 && g.hole[14][6] == 0 && d->drills == 0, "a worn-out drill went on drilling");

    Blank(5, 13);                       /* a stoat falls into a drilled hole as into a dug one */
    Floor(14, T_ROCK);
    d->drills = 1;
    Guard *gd = AddGuard(0, 13);
    Step(DIG_L);
    for (int f = 0; f < 60 * 4 && !gd->trapped; f++) Step(NONE);
    CHECK(gd->trapped && gd->b.x == 4 && gd->b.y == 14, "the stoat did not get stuck in the drilled hole");

    Blank(5, 14);                       /* wood makes pieces of ladder, each one climbed to put up the next */
    Step(USE);
    CHECK(!g.built[14][5], "a ladder was built with no wood");
    g.item[14][8] = ITEM_WOOD;
    Run(RIGHT, 0.6f);
    Run(NONE, 0.3f);
    CHECK(d->wood == WOOD_PIECES && d->b.x == 8, "walking over the wood did not pick it up (pieces %d)", d->wood);
    Input up = { .dy = -1 };
    for (int k = 0; k < WOOD_PIECES; k++) {
        Step(USE);
        Run(up, BUILD_TIME + 0.4f);
    }
    CHECK(g.built[14][8] && g.built[13][8] && g.built[12][8] && d->wood == 0, "three pieces of ladder should be up (wood left %d)", d->wood);
    CHECK(d->b.x == 8 && d->b.y == 11, "the digger should have climbed to the top of them (at %d,%d)", d->b.x, d->b.y);
    Run(NONE, 1);
    CHECK(d->b.y == 11, "the digger fell off the top of the ladder it built");
    Step(USE);
    CHECK(!g.built[11][8], "a fourth piece went up from three pieces of wood");

    Blank(5, 14);                       /* stoats climb what the digger builds */
    d->b.y = 11;
    d->wood = 0;
    for (int r = 11; r <= 14; r++) g.built[r][5] = true;
    AddGuard(9, 14);
    Run(NONE, 4);
    CHECK(g.state == ST_DEAD, "the stoat did not climb the built ladder to the digger");

    Blank(5, 9);                        /* not in the middle of earth, and earth under a built piece cannot be dug */
    Floor(10, T_EARTH);
    d->wood = 2;
    g.built[9][6] = true;
    Step(DIG_R);
    CHECK(g.hole[10][6] == 0, "the earth under a built ladder was dug");
    Step(DIG_L);
    Run(LEFT, 0.8f);
    Step(USE);
    CHECK(d->b.y == 10 && !g.built[10][4] && d->wood == 2, "a ladder was built inside a dug hole");

    for (int l = 0; l < NUM_LEVELS; l++) {      /* every level has one of each to find */
        game_new(&g, l, 1);
        int drills = 0, woods = 0;
        for (int y = 0; y < ROWS; y++)
            for (int c = 0; c < COLS; c++) { drills += g.item[y][c] == ITEM_DRILL; woods += g.item[y][c] == ITEM_WOOD; }
        CHECK(drills >= 1 && woods >= 1, "level %d has %d drills and %d bundles of wood", l + 1, drills, woods);
    }
}

/* ---------- two diggers ---------- */

/* Blank, with a second digger at (x, y). */
static void Second(int x, int y) {
    g.numPlayers = 2;
    g.players[1].b.x = x;
    g.players[1].b.y = y;
    g.players[1].b.face = -1;
}
static void Run2(Input a, Input b, float secs) {
    Input ins[MAX_PLAYERS] = { a, b };
    for (int f = 0; f < (int)(secs * 60); f++) game_update(&g, ins, DT);
}

static void TestTwoDiggers(void) {
    for (int l = 0; l < NUM_LEVELS; l++) {      /* each level has somewhere firm beside the first for the second to start */
        game_new(&g, l, 2);
        const Body *a = &g.players[0].b, *b = &g.players[1].b;
        CHECK(g.numPlayers == 2 && b->y == a->y && b->x != a->x && game_supported(&g, b->x, b->y, false, NULL) && !g.gold[b->y][b->x],
              "level %d: no good start for the second digger (first %d,%d second %d,%d)", l + 1, a->x, a->y, b->x, b->y);
    }

    Blank(5, 14);                       /* each answers to its own controls */
    Second(20, 14);
    Run2(RIGHT, LEFT, 0.5f);
    CHECK(g.players[0].b.x > 5 && g.players[1].b.x < 20, "the two diggers did not each follow their own controls (%d and %d)", g.players[0].b.x, g.players[1].b.x);

    Blank(5, 9);                        /* and digs its own holes */
    Second(20, 9);
    Floor(10, T_EARTH);
    Run2(DIG_L, DIG_R, DT);
    CHECK(g.hole[10][4] > 0 && g.hole[10][21] > 0, "each digger should dig beside itself");

    Blank(2, 14);                       /* a stoat goes for the nearer digger, and catching either costs the shared life */
    Second(22, 14);
    Guard *gd = AddGuard(15, 14);
    Run2(NONE, NONE, 0.5f);
    CHECK(gd->b.x > 15, "the stoat did not make for the nearer digger (column %d)", gd->b.x);
    Run2(NONE, NONE, 3);
    CHECK(g.state == ST_DEAD && g.deadWho == 2 && g.why == WHY_CAUGHT, "the stoat should have caught the second digger (state %d, who %d)", g.state, g.deadWho);
    Run2(NONE, NONE, 2);
    CHECK(g.lives == START_LIVES - 1 && g.numPlayers == 2, "the two should share the lives (lives %d)", g.lives);

    Blank(5, 14);                       /* either one out of the top finishes the level for both */
    Second(11, 14);
    g.revealed = true;
    for (int r = 0; r < ROWS - 1; r++) g.tile[r][11] = T_HIDDEN;
    Input up = { .dy = -1 };
    for (int f = 0; f < 60 * 8 && g.state == ST_PLAY; f++) Run2(NONE, up, DT);
    CHECK(g.state == ST_CLEAR && g.score == 1000, "the second digger climbing out did not finish the level");

    Blank(5, 14);                       /* a hole closing on the second buries it; then it leaves and the first plays on */
    Second(20, 9);
    Floor(10, T_EARTH);
    Floor(11, T_EARTH);
    Run2(NONE, DIG_L, DT);
    Run2(NONE, LEFT, HOLE_TIME + 0.2f);
    CHECK(g.deadWho == 2 && g.why == WHY_BURIED, "the second digger outlived a closing hole");
    game_drop_player(&g);
    CHECK(g.numPlayers == 1 && g.deadWho == 0, "dropping the second digger should leave one");
}

/* ---------- the network ----------
   A whole network game inside one program: a host and a guest talking over this machine's own
   loopback address. The guest's controls must work the second digger on the host, the guest's
   copy of the game must end up the same as the host's, and the state must stay small. */
static void TestNetwork(void) {
    static Game seen;                   /* the game as the guest sees it */
    Net *host = net_host(), *guest = net_guest();
    CHECK(host && guest, "could not open the network ports (is another copy running?)");
    if (!host || !guest) { net_close(host); net_close(guest); return; }

    char ips[4][16];
    int found = 0;
    for (int i = 0; i < 250 && !found; i++) { net_poll(host); net_poll(guest); found = net_found(guest, ips, 4); usleep(10000); }
    CHECK(found > 0, "the guest should hear the host announcing its game");

    CHECK(net_join(guest, "127.0.0.1"), "joining should start");
    for (int i = 0; i < 300 && !(net_ready(host) && net_ready(guest)); i++) { net_poll(host); net_poll(guest); usleep(5000); }
    CHECK(net_ready(host) && net_ready(guest), "host and guest should connect");

    game_new(&g, 0, 2);
    g.players[1].wood = 2;              /* something for the guest to build with */
    g.players[1].drills = 1;
    /* the guest starts out thinking it is another level, and is not told except by the state */
    game_new(&seen, 2, 2);
    static Game ahead;                  /* the same, played on by the guest through what the host has yet to hear */
    game_new(&ahead, 2, 2);
    Input ins[MAX_PLAYERS] = { { .dx = -1 }, { 0 } };     /* the host walks off left, the guest right; over before a stoat can reach either */
    const int FRAMES = 200;
    int startX = g.players[1].b.x, got = 0, biggest = 0, total = 0, sfx = 0;
    float off = 0;
    /* The guest always works from a state one frame old, as it would with a real line between
       them, so its own playing-on is what has to keep its digger where the host will put it. */
    for (int f = 0; f < FRAMES; f++) {
        Input mine = { .dx = f < 100 ? 1 : 0, .digL = f == 120, .digR = f == 160, .use = f == 180 };
        net_poll(guest);
        net_send_input(guest, &mine, DT);
        bool fresh = net_recv_state(guest, &seen);
        got += fresh;
        sfx |= seen.sfx;
        if (fresh) ahead = seen;
        net_predict(guest, &ahead, fresh);
        usleep(500);
        net_poll(host);
        net_recv_input(host, &ins[1], DT);
        game_update(&g, ins, DT);
        int size = net_send_state(host, &g, &ins[0]);
        if (size > biggest) biggest = size;
        total += size;
        g.sfx = 0;
        const Body *a = &ahead.players[1].b, *b = &g.players[1].b;
        if (got) off = fmaxf(off, hypotf(a->x + a->dx * a->t - b->x - b->dx * b->t, a->y + a->dy * a->t - b->y - b->dy * b->t));
        usleep(500);
    }
    for (int i = 0; i < 20; i++) { net_poll(host); net_poll(guest); net_recv_state(guest, &seen); usleep(1000); }
    CHECK(got > FRAMES - 30, "the guest should get the state nearly every frame (got %d of %d)", got, FRAMES);
    CHECK(g.state == ST_PLAY && g.lives == START_LIVES, "the game should still be in play (state %d)", g.state);
    CHECK(g.players[1].b.x > startX + 5, "the guest's controls should work the second digger on the host");
    CHECK(g.players[0].b.x < 8 && ahead.players[0].b.x == g.players[0].b.x, "the host's own digger should have walked left, and the guest have it there too");
    CHECK(off < 0.02f, "playing on from an old state, the guest should have its digger where the host does (%.3f tiles out)", off);
    /* the mistake to keep clear of: sending the Game whole, tile grid and all, sixty times a second */
    CHECK(biggest > 0 && biggest <= 512 && biggest * 6 < (int)sizeof(Game),
          "the state sent should be small: the biggest was %d bytes, the Game is %d", biggest, (int)sizeof(Game));
    CHECK(total < FRAMES * 512, "play should cost only a few kilobytes a second on the line (%d bytes for %d frames)", total, FRAMES);

    bool same = seen.level == g.level && memcmp(seen.tile, g.tile, sizeof g.tile) == 0 && memcmp(seen.gold, g.gold, sizeof g.gold) == 0 &&
                seen.time == g.time && seen.rng == g.rng && seen.score == g.score && seen.lives == g.lives && seen.state == g.state &&
                memcmp(seen.item, g.item, sizeof g.item) == 0 && memcmp(seen.built, g.built, sizeof g.built) == 0 &&
                seen.players[1].wood == g.players[1].wood && seen.players[1].drills == g.players[1].drills && seen.players[1].act == g.players[1].act &&
                seen.goldLeft == g.goldLeft && seen.numGuards == g.numGuards && seen.numPlayers == g.numPlayers;
    int holes = 0;
    for (int y = 0; y < ROWS; y++)
        for (int x = 0; x < COLS; x++) {
            same &= (seen.hole[y][x] > 0) == (g.hole[y][x] > 0) && fabsf(seen.hole[y][x] - g.hole[y][x]) < 0.001f;
            holes += g.hole[y][x] > 0;
        }
    for (int i = 0; i < MAX_PLAYERS + MAX_GUARDS; i++) {
        const Body *a = i < MAX_PLAYERS ? &seen.players[i].b : &seen.guards[i - MAX_PLAYERS].b;
        const Body *b = i < MAX_PLAYERS ? &g.players[i].b : &g.guards[i - MAX_PLAYERS].b;
        same &= a->x == b->x && a->y == b->y && a->dx == b->dx && a->dy == b->dy && a->face == b->face && a->falling == b->falling &&
                fabsf(a->t - b->t) < 0.001f && a->anim == b->anim;
    }
    for (int i = 0; i < g.numGuards; i++)
        same &= seen.guards[i].trapped == g.guards[i].trapped && seen.guards[i].hasGold == g.guards[i].hasGold &&
                fabsf(seen.guards[i].trapTime - g.guards[i].trapTime) < 0.001f;
    CHECK(same, "the guest's copy of the game should match the host's");
    int built = 0, items = 0;
    for (int y = 0; y < ROWS; y++)
        for (int x = 0; x < COLS; x++) { built += seen.built[y][x]; items += seen.item[y][x] != ITEM_NONE; }
    CHECK(built == 1 && g.players[1].wood == 1 && (sfx & SFX_BUILD), "the guest's ladder should be built on the host and shown to the guest (built %d)", built);
    CHECK(items == 1 && seen.players[0].wood == WOOD_PIECES && (sfx & SFX_PICK), "the guest should see the host pick up the wood it walks over (tools still lying %d)", items);
    CHECK(holes > 0 && (sfx & SFX_DIG), "the guest's digging should reach the host, and the sound of it come back (holes %d)", holes);

    net_close(guest);
    for (int i = 0; i < 100 && !net_dropped(host); i++) { net_poll(host); usleep(2000); }
    CHECK(net_dropped(host), "the host should notice the guest leaving");
    net_close(host);

    /* a guest with nobody to join gives up rather than hanging */
    guest = net_guest();
    net_join(guest, "127.0.0.1");
    for (int i = 0; i < 400 && !net_failed(guest); i++) { net_poll(guest); usleep(10000); }
    CHECK(net_failed(guest) && !net_ready(guest), "joining with no host should fail cleanly");
    net_close(guest);
    printf("network: biggest state %d bytes, %d a frame on average; the Game itself is %d\n", biggest, total / FRAMES, (int)sizeof(Game));
}

int selftest(void) {
    TestLevels();
    TestFalling();
    TestDigging();
    TestVineAndEarth();
    TestWayOut();
    TestStoats();
    TestLives();
    TestSoak();
    TestTools();
    TestTwoDiggers();
    TestNetwork();
    printf(fails ? "%d checks failed\n" : "all checks passed\n", fails);
    return fails ? 1 : 0;
}
