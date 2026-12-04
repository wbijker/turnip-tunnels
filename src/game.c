#include "game.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

/* ---------- rules ----------
   Everything happens on the tile grid. Nobody can jump: the only ways about are walking, roots
   (ladders), vines (bars) and falling. The digger digs the earth diagonally below; holes close
   again after HOLE_TIME and whoever is still inside is buried. */

static unsigned Rnd(Game *g) {
    g->rng = g->rng * 1664525u + 1013904223u;
    return g->rng >> 16;
}

static bool Solid(int t) { return t == T_EARTH || t == T_ROCK; }

/* Falls gather speed, and the stride eases in and out, so nothing starts or stops with a jolt. */
static void Ease(Body *b, float dt) {
    if (b->falling) {
        if (b->fallV < FALL_START) b->fallV = FALL_START;
        b->fallV += FALL_ACCEL * dt;
        if (b->fallV > FALL_SPEED) b->fallV = FALL_SPEED;
    } else b->fallV = FALL_START;
    float want = (b->dx || b->dy) && !b->falling ? 1 : 0;
    float k = dt * 14;
    b->run += (want - b->run) * (k > 1 ? 1 : k);
}

/* What a tile acts as: the edges and the bottom are rock, above the top is open air, an open hole
   is empty, and the way out is a ladder once revealed. With `plan` set, holes count as the earth
   they were: that is how the stoats see the world, which is why they walk into them. */
int game_tile(const Game *g, int x, int y, bool plan) {
    if (x < 0 || x >= COLS || y >= ROWS) return T_ROCK;
    if (y < 0) return T_EMPTY;
    int t = g->tile[y][x];
    if ((t == T_EARTH || t == T_ROCK) && g->hole[y][x] > 0 && !plan) return T_EMPTY;
    if (t == T_EMPTY && g->built[y][x]) return T_ROOT;
    if (t == T_HIDDEN) return g->revealed ? T_ROOT : T_EMPTY;
    return t;
}

static bool Active(const Guard *gd) { return gd->respawn <= 0; }

static bool TrappedGuardAt(const Game *g, int x, int y, const Guard *self) {
    for (int i = 0; i < g->numGuards; i++) {
        const Guard *gd = &g->guards[i];
        if (gd != self && Active(gd) && gd->trapped && gd->b.x == x && gd->b.y == y) return true;
    }
    return false;
}

/* Standing here, do you stay put? On a root or a vine, on anything solid, on the top of a root,
   or on the head of a trapped stoat. */
bool game_supported(const Game *g, int x, int y, bool plan, const Guard *self) {
    int t = game_tile(g, x, y, plan);
    if (t == T_ROOT || t == T_VINE) return true;
    int below = game_tile(g, x, y + 1, plan);
    if (Solid(below) || below == T_ROOT) return true;
    return !plan && TrappedGuardAt(g, x, y + 1, self);
}

static bool CanStep(const Game *g, int x, int y, int dx, int dy, bool plan) {
    if (dx) return !Solid(game_tile(g, x + dx, y, plan));
    if (dy < 0) return y > 0 && game_tile(g, x, y, plan) == T_ROOT && !Solid(game_tile(g, x, y - 1, plan));
    return !Solid(game_tile(g, x, y + 1, plan));
}

/* The steps open from a tile: only down when there is nothing to stand on. */
int game_moves(const Game *g, int x, int y, bool plan, int out[4][2]) {
    static const int D[4][2] = { { -1, 0 }, { 1, 0 }, { 0, -1 }, { 0, 1 } };
    if (!game_supported(g, x, y, plan, NULL)) {
        out[0][0] = 0;
        out[0][1] = 1;
        return 1;
    }
    int n = 0;
    for (int i = 0; i < 4; i++)
        if (CanStep(g, x, y, D[i][0], D[i][1], plan)) {
            out[n][0] = D[i][0];
            out[n][1] = D[i][1];
            n++;
        }
    return n;
}

float game_guard_speed(const Game *g) {
    float s = 2.6f + 0.35f * g->lap;
    return s > 4.0f ? 4.0f : s;
}

/* The second digger starts beside the first: on the nearest clear, firm tile of the same row that
   can be walked to, or failing that on the very same tile. */
static void PlaceSecond(Game *g) {
    const Body *a = &g->players[0].b;
    Body *b = &g->players[1].b;
    b->x = a->x;
    b->y = a->y;
    for (int d = 1; d < COLS; d++)
        for (int s = 1; s >= -1; s -= 2) {
            int x = a->x + s * d;
            if (x < 0 || x >= COLS || g->tile[a->y][x] != T_EMPTY || g->gold[a->y][x] || g->item[a->y][x] || !game_supported(g, x, a->y, false, NULL)) continue;
            bool clear = true;
            for (int k = 1; k < d; k++) clear &= !Solid(g->tile[a->y][a->x + s * k]);
            for (int i = 0; i < g->numGuards; i++) clear &= !(g->guards[i].b.x == x && g->guards[i].b.y == a->y);
            if (!clear) continue;
            b->x = x;
            b->face = -s;               /* they start facing each other */
            return;
        }
}

void game_drop_player(Game *g) {
    g->numPlayers = 1;
    g->deadWho &= 1;
}

void game_load(Game *g, const char *const rows[ROWS]) {
    int level = g->level, lap = g->lap, lives = g->lives, score = g->score, players = g->numPlayers;
    memset(g, 0, sizeof *g);
    g->numPlayers = players < 1 ? 1 : players > MAX_PLAYERS ? MAX_PLAYERS : players;
    g->level = level;
    g->lap = lap;
    g->lives = lives;
    g->score = score;
    g->rng = 7919u * (unsigned)(level + 1) + (unsigned)lap;
    g->state = ST_READY;
    for (int i = 0; i < MAX_PLAYERS; i++) g->players[i].b.face = 1;
    for (int y = 0; y < ROWS; y++)
        for (int x = 0; x < COLS; x++) {
            int t = T_EMPTY;
            switch (rows[y][x]) {
            case '#': t = T_EARTH; break;
            case '@': t = T_ROCK; break;
            case 'H': t = T_ROOT; break;
            case '-': t = T_VINE; break;
            case '^': t = T_HIDDEN; break;
            case '$': g->gold[y][x] = true; g->goldLeft++; break;
            case 'D': g->item[y][x] = ITEM_DRILL; break;
            case 'W': g->item[y][x] = ITEM_WOOD; break;
            case 'P': g->players[0].b.x = x; g->players[0].b.y = y; break;
            case 'G':
                if (g->numGuards < MAX_GUARDS) {
                    Guard *gd = &g->guards[g->numGuards++];
                    gd->b.x = x;
                    gd->b.y = y;
                    gd->b.face = -1;
                }
                break;
            }
            g->tile[y][x] = (unsigned char)t;
        }
    if (g->numPlayers > 1) PlaceSecond(g);
}

void game_new(Game *g, int level, int players) {
    memset(g, 0, sizeof *g);
    g->numPlayers = players;
    g->level = level % NUM_LEVELS;
    g->lives = START_LIVES;
    game_load(g, LEVELS[g->level].rows);
}

static void Die(Game *g, int why, int who) {
    if (g->state == ST_DEAD && g->stateTime == 0) g->deadWho |= 1 << who;      /* both in the same instant */
    if (g->state != ST_PLAY) return;
    g->state = ST_DEAD;
    g->stateTime = 0;
    g->why = why;
    g->deadWho = 1 << who;
    g->sfx |= SFX_DIE;
}

/* ---------- the digger ---------- */

static bool TryDig(Game *g, Digger *d, int dir) {
    Body *b = &d->b;
    int tx = b->x + dir, ty = b->y + 1;
    if (tx < 0 || tx >= COLS || ty >= ROWS) return false;
    bool drill = g->tile[ty][tx] == T_ROCK && d->drills > 0;       /* rock gives way only to a drill */
    if ((g->tile[ty][tx] != T_EARTH && !drill) || g->hole[ty][tx] > 0) return false;
    /* the ground must have nothing on it: no root, vine, turnip, tool or more ground */
    if (game_tile(g, tx, b->y, false) != T_EMPTY || g->gold[b->y][tx] || g->item[b->y][tx]) return false;
    g->hole[ty][tx] = HOLE_TIME;
    d->digBusy = drill ? DRILL_TIME : DIG_TIME;
    d->act = drill ? ACT_DRILL : ACT_DIG;
    d->digDir = dir;
    b->face = dir;
    if (drill) d->drills--;
    g->sfx |= drill ? SFX_DRILL : SFX_DIG;
    return true;
}

/* A piece of ladder goes up on the tile he stands in, if it is open air: from it he can climb to
   the tile above, and from the top of it put up the next. The stoats can use it too. */
static bool TryBuild(Game *g, Digger *d) {
    Body *b = &d->b;
    if (d->wood <= 0 || b->y < 0 || g->tile[b->y][b->x] != T_EMPTY || g->built[b->y][b->x]) return false;
    g->built[b->y][b->x] = true;
    d->wood--;
    d->digBusy = BUILD_TIME;
    d->act = ACT_BUILD;
    g->sfx |= SFX_BUILD;
    return true;
}

static void PlayerDecide(Game *g, Digger *d, const Input *in) {
    Body *b = &d->b;
    if (!game_supported(g, b->x, b->y, false, NULL)) {      /* falling: no steering */
        b->falling = true;
        b->dy = 1;
        return;
    }
    if (b->falling) {
        b->falling = false;
        g->sfx |= SFX_LAND;
    }
    if (d->digWant) {
        int dir = d->digWant;
        d->digWant = 0;
        if (TryDig(g, d, dir)) return;
    }
    if (d->useWantTime > 0) {
        d->useWantTime = 0;
        if (TryBuild(g, d)) return;
    }
    int here = game_tile(g, b->x, b->y, false);
    if (in->dy < 0) {
        if (b->y == 0 && here == T_ROOT && g->goldLeft == 0) { b->dy = -1; return; }       /* up and out */
        if (CanStep(g, b->x, b->y, 0, -1, false)) { b->dy = -1; return; }
    }
    if (in->dy > 0 && CanStep(g, b->x, b->y, 0, 1, false) && !TrappedGuardAt(g, b->x, b->y + 1, NULL)) {
        b->dy = 1;
        b->falling = here != T_ROOT && game_tile(g, b->x, b->y + 1, false) != T_ROOT;      /* let go of a vine */
        return;
    }
    if (in->dx) {
        b->face = in->dx;
        if (CanStep(g, b->x, b->y, in->dx, 0, false)) b->dx = in->dx;
    }
}

static void PlayerArrive(Game *g, Digger *d) {
    Body *b = &d->b;
    b->x += b->dx;
    b->y += b->dy;
    b->dx = b->dy = 0;
    b->t = 0;
    if (b->y < 0) {                     /* climbed out of the top */
        g->state = ST_CLEAR;
        g->stateTime = 0;
        g->score += 1000;
        g->lives++;
        g->sfx |= SFX_CLEAR;
        return;
    }
    if (g->item[b->y][b->x]) {          /* a tool: what is left of one already carried is kept */
        if (g->item[b->y][b->x] == ITEM_DRILL) d->drills += DRILL_HOLES;
        else d->wood += WOOD_PIECES;
        g->item[b->y][b->x] = ITEM_NONE;
        g->sfx |= SFX_PICK;
    }
    if (g->gold[b->y][b->x]) {
        g->gold[b->y][b->x] = false;
        g->score += 100;
        g->goldLeft--;
        g->sfx |= SFX_GOLD;
        if (g->goldLeft == 0) {
            g->revealed = true;
            g->sfx |= SFX_REVEAL;
        }
    }
}

static void UpdatePlayer(Game *g, Digger *d, const Input *in, float dt) {
    Body *b = &d->b;
    /* a dig pressed mid-step is remembered until the digger is square on a tile */
    if (in->digL) { d->digWant = -1; d->digWantTime = 0.3f; }
    if (in->digR) { d->digWant = 1; d->digWantTime = 0.3f; }
    if (d->digWantTime > 0) d->digWantTime -= dt;
    else d->digWant = 0;
    if (in->use) d->useWantTime = 0.3f;
    else if (d->useWantTime > 0) d->useWantTime -= dt;
    if (d->digBusy > 0) {
        d->digBusy -= dt;
        return;
    }
    /* turning back mid-step, so the controls never feel stuck to the grid */
    if (!b->falling && b->t > 0) {
        bool back = false;
        if (b->dx && !b->dy && in->dx == -b->dx) back = true;
        if (b->dy && !b->dx && in->dy == -b->dy && b->y + b->dy >= 0 &&
            game_tile(g, b->x, b->y, false) == T_ROOT && game_tile(g, b->x, b->y + b->dy, false) == T_ROOT) back = true;
        if (back) {
            b->x += b->dx;
            b->y += b->dy;
            b->dx = -b->dx;
            b->dy = -b->dy;
            b->t = 1 - b->t;
            if (b->dx) b->face = b->dx;
        }
    }
    float left = dt;
    for (int i = 0; i < 4 && left > 0; i++) {
        if (!b->dx && !b->dy) {
            PlayerDecide(g, d, in);
            if (!b->dx && !b->dy) break;
        }
        float speed = b->falling ? (b->fallV > FALL_START ? b->fallV : FALL_START) : PLAYER_SPEED;
        float need = (1 - b->t) / speed;
        if (need > left) {
            b->t += left * speed;
            b->anim += left * speed;
            left = 0;
        } else {
            left -= need;
            b->anim += need * speed;
            PlayerArrive(g, d);
            if (g->state != ST_PLAY) return;
        }
    }
}

/* ---------- the stoats ---------- */

static bool Occupied(const Game *g, const Guard *self, int x, int y) {
    for (int i = 0; i < g->numGuards; i++) {
        const Guard *o = &g->guards[i];
        if (o == self || !Active(o)) continue;
        if ((o->b.x == x && o->b.y == y) || (o->b.x + o->b.dx == x && o->b.y + o->b.dy == y)) return true;
    }
    return false;
}

/* How far a tile is from the nearest digger, rows counting four times as much as columns; 0 on a digger's tile. */
static int Away(const Game *g, int x, int y) {
    int best = 1 << 20;
    for (int i = 0; i < g->numPlayers; i++) {
        int px = g->players[i].b.x, py = g->players[i].b.y < 0 ? 0 : g->players[i].b.y;
        int score = abs(y - py) * 4 + abs(x - px);
        if (score < best) best = score;
    }
    return best;
}

/* Where to step next: the first step of the shortest way to a digger, whichever is nearer. If
   there is no way, head for the reachable tile nearest a digger's row, then its column. Open
   holes are not seen. */
static void Think(const Game *g, const Guard *gd, int *odx, int *ody) {
    static short dist[ROWS][COLS];
    static signed char first[ROWS][COLS][2];
    static short queue[ROWS * COLS][2];
    memset(dist, -1, sizeof dist);
    int sx = gd->b.x, sy = gd->b.y;
    int head = 0, tail = 0;
    dist[sy][sx] = 0;
    first[sy][sx][0] = first[sy][sx][1] = 0;
    queue[tail][0] = (short)sx;
    queue[tail++][1] = (short)sy;
    int bx = sx, by = sy, bestScore = Away(g, sx, sy);
    while (head < tail) {
        int x = queue[head][0], y = queue[head++][1];
        if (Away(g, x, y) == 0) { bx = x; by = y; break; }
        int out[4][2], n = game_moves(g, x, y, true, out);
        for (int i = 0; i < n; i++) {
            int nx = x + out[i][0], ny = y + out[i][1];
            if (nx < 0 || nx >= COLS || ny < 0 || ny >= ROWS || dist[ny][nx] >= 0) continue;
            dist[ny][nx] = (short)(dist[y][x] + 1);
            bool start = x == sx && y == sy;
            first[ny][nx][0] = (signed char)(start ? out[i][0] : first[y][x][0]);
            first[ny][nx][1] = (signed char)(start ? out[i][1] : first[y][x][1]);
            queue[tail][0] = (short)nx;
            queue[tail++][1] = (short)ny;
            int score = Away(g, nx, ny);
            if (score < bestScore) { bestScore = score; bx = nx; by = ny; }
        }
    }
    *odx = first[by][bx][0];
    *ody = first[by][bx][1];
}

static void GuardDecide(Game *g, Guard *gd) {
    Body *b = &gd->b;
    if (!game_supported(g, b->x, b->y, false, gd)) {
        if (!Occupied(g, gd, b->x, b->y + 1)) {
            b->dy = 1;
            b->falling = true;
        }
        return;
    }
    b->falling = false;
    int dx, dy;
    Think(g, gd, &dx, &dy);
    if ((dx || dy) && CanStep(g, b->x, b->y, dx, dy, false) && !Occupied(g, gd, b->x + dx, b->y + dy)) {
        b->dx = dx;
        b->dy = dy;
        if (dx) b->face = dx;
        return;
    }
    /* blocked, most often by another stoat: after a moment shuffle off some other way */
    if (gd->stuck > 0.7f) {
        gd->stuck = 0;
        int out[4][2], n = game_moves(g, b->x, b->y, false, out);
        if (n) {
            int k = (int)(Rnd(g) % (unsigned)n);
            if (!Occupied(g, gd, b->x + out[k][0], b->y + out[k][1])) {
                b->dx = out[k][0];
                b->dy = out[k][1];
                if (b->dx) b->face = b->dx;
            }
        }
    }
}

static void GuardArrive(Game *g, Guard *gd) {
    Body *b = &gd->b;
    b->x += b->dx;
    b->y += b->dy;
    b->dx = b->dy = 0;
    b->t = 0;
    int x = b->x, y = b->y;
    if (g->hole[y][x] > 0) {            /* into a hole: stuck, and the turnip pops out */
        gd->trapped = true;
        gd->trapTime = TRAP_TIME;
        b->falling = false;
        g->score += 50;
        g->sfx |= SFX_TRAP;
        if (gd->hasGold && y > 0 && game_tile(g, x, y - 1, false) == T_EMPTY && !g->gold[y - 1][x]) {
            g->gold[y - 1][x] = true;
            gd->hasGold = false;
        }
        return;
    }
    if (g->gold[y][x] && !gd->hasGold && Rnd(g) % 100 < 60) {
        g->gold[y][x] = false;
        gd->hasGold = true;
        gd->carry = 6 + (float)(Rnd(g) % 8);
    } else if (gd->hasGold && gd->carry <= 0 && g->tile[y][x] == T_EMPTY && !g->gold[y][x] && Solid(game_tile(g, x, y + 1, false))) {
        g->gold[y][x] = true;           /* tired of carrying it */
        gd->hasGold = false;
    }
}

/* Buried: the stoat comes back at the top of the screen, so there is no getting rid of them. */
static void KillGuard(Game *g, Guard *gd) {
    Body *b = &gd->b;
    g->score += 100;
    g->sfx |= SFX_CRUSH;
    if (gd->hasGold)                    /* a turnip it still held is left in the first free tile above */
        for (int y = b->y - 1; y >= 0; y--)
            if (g->tile[y][b->x] == T_EMPTY && !g->gold[y][b->x]) {
                g->gold[y][b->x] = true;
                gd->hasGold = false;
                break;
            }
    int x = b->x, y = 0;
    for (int tries = 0; tries < 400; tries++) {
        x = (int)(Rnd(g) % COLS);
        y = tries / 100;
        if (g->tile[y][x] == T_EMPTY && !Occupied(g, gd, x, y)) break;
    }
    bool gold = gd->hasGold;
    memset(gd, 0, sizeof *gd);
    gd->hasGold = gold;
    gd->carry = 4;
    gd->b.x = x;
    gd->b.y = y;
    gd->b.face = 1;
    gd->respawn = 1.2f;
}

static void UpdateGuard(Game *g, Guard *gd, float dt) {
    Body *b = &gd->b;
    if (gd->respawn > 0) {
        gd->respawn -= dt;
        return;
    }
    if (gd->carry > 0) gd->carry -= dt;
    if (gd->trapped) {
        b->anim += dt * 6;
        gd->trapTime -= dt;
        if (gd->trapTime > 0) return;
        /* climb out towards the nearer digger, unless one is standing on its head */
        bool onHead = false;
        int side = 1, near = 1 << 20;
        for (int i = 0; i < g->numPlayers; i++) {
            const Body *p = &g->players[i].b;
            onHead |= (p->x == b->x && p->y == b->y - 1) || (p->x + p->dx == b->x && p->y + p->dy == b->y - 1);
            if (abs(p->x - b->x) < near) { near = abs(p->x - b->x); side = p->x >= b->x ? 1 : -1; }
        }
        for (int k = 0; k < 2 && gd->trapped && !onHead && b->y > 0; k++, side = -side)
            if (!Solid(game_tile(g, b->x, b->y - 1, false)) && !Solid(game_tile(g, b->x + side, b->y - 1, false)) &&
                !Occupied(g, gd, b->x, b->y - 1) && !Occupied(g, gd, b->x + side, b->y - 1)) {
                gd->trapped = false;
                b->dx = side;
                b->dy = -1;
                b->face = side;
            }
        if (gd->trapped) { gd->trapTime = 0.25f; return; }
    }
    float left = dt;
    for (int i = 0; i < 4 && left > 0; i++) {
        if (!b->dx && !b->dy) {
            GuardDecide(g, gd);
            if (!b->dx && !b->dy) { gd->stuck += left; break; }
            gd->stuck = 0;
        }
        float speed = b->falling ? (b->fallV > FALL_START ? b->fallV : FALL_START) : game_guard_speed(g);
        float need = (1 - b->t) / speed;
        if (need > left) {
            b->t += left * speed;
            b->anim += left * speed;
            left = 0;
        } else {
            left -= need;
            b->anim += need * speed;
            GuardArrive(g, gd);
            if (gd->trapped) break;
        }
    }
}

/* ---------- the level ---------- */

static void CloseHole(Game *g, int x, int y) {
    for (int i = 0; i < g->numPlayers; i++) {
        const Body *p = &g->players[i].b;
        if ((p->x == x && p->y == y && p->t <= 0.5f) || (p->x + p->dx == x && p->y + p->dy == y && p->t > 0.5f))
            Die(g, WHY_BURIED, i);
    }
    for (int i = 0; i < g->numGuards; i++) {
        Guard *gd = &g->guards[i];
        if (!Active(gd)) continue;
        bool in = gd->trapped && gd->b.x == x && gd->b.y == y;
        bool entering = (gd->b.dx || gd->b.dy) && gd->b.x + gd->b.dx == x && gd->b.y + gd->b.dy == y;
        if (in || entering) KillGuard(g, gd);
    }
}

void game_update(Game *g, const Input in[MAX_PLAYERS], float dt) {
    g->time += dt;
    g->stateTime += dt;
    if (g->state == ST_READY) {         /* the level waits for the first key */
        bool go = false;
        for (int i = 0; i < g->numPlayers; i++) go |= in[i].dx || in[i].dy || in[i].digL || in[i].digR;
        if (!go) return;
        g->state = ST_PLAY;
        g->stateTime = 0;
    } else if (g->state == ST_DEAD) {
        if (g->stateTime < 1.6f) return;
        if (--g->lives <= 0) {
            g->state = ST_OVER;
            g->stateTime = 0;
            g->sfx |= SFX_OVER;
        } else game_load(g, LEVELS[g->level].rows);
        return;
    } else if (g->state == ST_CLEAR) {
        if (g->stateTime < 2.2f) return;
        if (++g->level >= NUM_LEVELS) { g->level = 0; g->lap++; }
        game_load(g, LEVELS[g->level].rows);
        return;
    } else if (g->state == ST_OVER) return;

    for (int i = 0; i < g->numPlayers; i++)
        if (in[i].giveUp) Die(g, WHY_GAVE_UP, i);
    if (g->state != ST_PLAY) return;

    for (int y = 0; y < ROWS; y++)
        for (int x = 0; x < COLS; x++)
            if (g->hole[y][x] > 0 && (g->hole[y][x] -= dt) <= 0) {
                g->hole[y][x] = 0;
                CloseHole(g, x, y);
            }
    if (g->state != ST_PLAY) return;

    for (int i = 0; i < g->numPlayers; i++) {
        UpdatePlayer(g, &g->players[i], &in[i], dt);
        Ease(&g->players[i].b, dt);
        if (g->state != ST_PLAY) return;        /* one of them out of the top finishes the level for both */
    }
    for (int i = 0; i < g->numGuards; i++) {
        UpdateGuard(g, &g->guards[i], dt);
        Ease(&g->guards[i].b, dt);
    }

    /* a stoat's touch is the end; standing on a trapped one's head is a whole tile away and safe */
    for (int k = 0; k < g->numPlayers; k++) {
        const Body *p = &g->players[k].b;
        float px = p->x + p->dx * p->t, py = p->y + p->dy * p->t;
        for (int i = 0; i < g->numGuards; i++) {
            const Guard *gd = &g->guards[i];
            if (!Active(gd)) continue;
            float gx = gd->b.x + gd->b.dx * gd->b.t, gy = gd->b.y + gd->b.dy * gd->b.t;
            if (fabsf(px - gx) < 0.6f && fabsf(py - gy) < 0.6f) Die(g, WHY_CAUGHT, k);
        }
    }
}
