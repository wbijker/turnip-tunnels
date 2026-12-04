#include "game.h"
#include <stdio.h>
#include <string.h>

/* ---------- headless rules test: ./tunnels --selftest ----------
   Runs the rules with no window and checks the ones that are easy to break, and that every
   level can be finished. */

static Game g;
static int fails;
#define DT (1 / 60.0f)
#define CHECK(cond, ...) do { if (!(cond)) { fails++; printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); } } while (0)

static void Step(Input in) { game_update(&g, &in, DT); }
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
    g.msg = "";
    g.rng = 1;
    g.player.x = x;
    g.player.y = y;
    g.player.face = 1;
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
                CHECK(strchr(".#@H-%^$PG", c) != NULL, "level %d has an unknown tile '%c'", l + 1, c);
                players += c == 'P';
                guards += c == 'G';
                golds += c == '$';
            }
        }
        if (!ok) continue;
        CHECK(players == 1, "level %d has %d diggers", l + 1, players);
        CHECK(guards >= 1 && guards <= MAX_GUARDS, "level %d has %d stoats", l + 1, guards);
        CHECK(golds >= 1, "level %d has no turnips", l + 1);

        game_new(&g, l);
        int sx = g.player.x, sy = g.player.y;
        static bool fromStart[ROWS][COLS], fromGold[ROWS][COLS];
        Reach(sx, sy, fromStart);
        for (int y = 0; y < ROWS; y++)
            for (int x = 0; x < COLS; x++) {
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
    CHECK(g.player.x >= 5 && g.player.y == 14, "a fall from 5,5 ended at %d,%d", g.player.x, g.player.y);
    Blank(5, 5);
    Run(NONE, 0.5f);
    CHECK(g.player.x == 5, "the digger drifted to column %d while falling", g.player.x);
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
    CHECK(g.player.x == 4 && g.player.y == 10, "the digger did not drop into its hole (at %d,%d)", g.player.x, g.player.y);
    Run(LEFT, HOLE_TIME);
    CHECK(g.state == ST_DEAD || g.lives == START_LIVES - 1, "the digger outlived a closing hole");

    Blank(5, 9);                        /* one layer of earth: dig, step in and drop through */
    Floor(10, T_EARTH);
    Step(DIG_R);
    Run(RIGHT, 0.6f);
    Run(NONE, 1);
    CHECK(g.player.y == 14, "the digger did not drop through a dug floor (row %d)", g.player.y);
}

static void TestVineAndLooseEarth(void) {
    Blank(5, 5);
    for (int c = 5; c <= 9; c++) g.tile[5][c] = T_VINE;
    Run(NONE, 1);
    CHECK(g.player.y == 5, "the digger fell off a vine");
    Run(RIGHT, 0.3f);
    Run(NONE, 0.3f);
    CHECK(g.player.x > 5 && g.player.y == 5, "the digger did not swing along the vine (at %d,%d)", g.player.x, g.player.y);
    Step(DOWN);
    Run(NONE, 2);
    CHECK(g.player.y == 14, "pressing down did not let go of the vine");

    Blank(5, 9);
    Floor(10, T_EARTH);
    g.tile[10][7] = T_LOOSE;
    Run(RIGHT, 0.2f);
    CHECK(g.player.y == 9, "the digger fell through sound earth");
    Run(RIGHT, 2);
    CHECK(g.player.y == 14, "loose earth held the digger up (row %d)", g.player.y);
}

static void TestWayOut(void) {
    Blank(12, 14);
    g.gold[14][7] = true;
    g.goldLeft = 1;
    for (int r = 0; r < ROWS - 1; r++) g.tile[r][10] = T_HIDDEN;
    Input upLeft = { .dx = -1, .dy = -1 }, upRight = { .dx = 1, .dy = -1 };
    Run(upLeft, 1.5f);
    CHECK(g.player.y == 14, "the way out could be climbed before it showed");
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
    CHECK(g.state == ST_PLAY && g.player.y == 9 && g.player.x <= 8, "the digger could not cross on the stoat's head (at %d,%d)", g.player.x, g.player.y);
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
        game_new(&g, l);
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
            const Body *p = &g.player;
            if (p->x < 0 || p->x >= COLS || p->y < -1 || p->y >= ROWS) { CHECK(false, "level %d: the digger left the grid at %d,%d", l + 1, p->x, p->y); return; }
        }
    }
}

int selftest(void) {
    TestLevels();
    TestFalling();
    TestDigging();
    TestVineAndLooseEarth();
    TestWayOut();
    TestStoats();
    TestLives();
    TestSoak();
    printf(fails ? "%d checks failed\n" : "all checks passed\n", fails);
    return fails ? 1 : 0;
}
