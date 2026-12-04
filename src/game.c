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
    if (t == T_EARTH && g->hole[y][x] > 0 && !plan) return T_EMPTY;
    if (t == T_HIDDEN) return g->revealed ? T_ROOT : T_EMPTY;
    if (t == T_LOOSE) return T_EMPTY;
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

void game_load(Game *g, const char *const rows[ROWS]) {
    int level = g->level, lap = g->lap, lives = g->lives, score = g->score;
    memset(g, 0, sizeof *g);
    g->level = level;
    g->lap = lap;
    g->lives = lives;
    g->score = score;
    g->rng = 7919u * (unsigned)(level + 1) + (unsigned)lap;
    g->state = ST_READY;
    g->msg = "";
    g->player.face = 1;
    for (int y = 0; y < ROWS; y++)
        for (int x = 0; x < COLS; x++) {
            int t = T_EMPTY;
            switch (rows[y][x]) {
            case '#': t = T_EARTH; break;
            case '@': t = T_ROCK; break;
            case 'H': t = T_ROOT; break;
            case '-': t = T_VINE; break;
            case '%': t = T_LOOSE; break;
            case '^': t = T_HIDDEN; break;
            case '$': g->gold[y][x] = true; g->goldLeft++; break;
            case 'P': g->player.x = x; g->player.y = y; break;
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
}

void game_new(Game *g, int level) {
    memset(g, 0, sizeof *g);
    g->level = level % NUM_LEVELS;
    g->lives = START_LIVES;
    game_load(g, LEVELS[g->level].rows);
}

static void Die(Game *g, const char *why) {
    if (g->state != ST_PLAY) return;
    g->state = ST_DEAD;
    g->stateTime = 0;
    g->msg = why;
    g->sfx |= SFX_DIE;
}

/* ---------- the digger ---------- */

static bool TryDig(Game *g, int dir) {
    Body *b = &g->player;
    int tx = b->x + dir, ty = b->y + 1;
    if (tx < 0 || tx >= COLS || ty >= ROWS) return false;
    if (g->tile[ty][tx] != T_EARTH || g->hole[ty][tx] > 0) return false;
    /* the earth must have nothing on it: no root, vine, turnip or more earth */
    if (game_tile(g, tx, b->y, false) != T_EMPTY || g->gold[b->y][tx]) return false;
    g->hole[ty][tx] = HOLE_TIME;
    g->digBusy = DIG_TIME;
    g->digDir = dir;
    b->face = dir;
    g->sfx |= SFX_DIG;
    return true;
}

static void PlayerDecide(Game *g, const Input *in) {
    Body *b = &g->player;
    if (!game_supported(g, b->x, b->y, false, NULL)) {      /* falling: no steering */
        b->falling = true;
        b->dy = 1;
        return;
    }
    if (b->falling) {
        b->falling = false;
        g->sfx |= SFX_LAND;
    }
    if (g->digWant) {
        int dir = g->digWant;
        g->digWant = 0;
        if (TryDig(g, dir)) return;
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

static void PlayerArrive(Game *g) {
    Body *b = &g->player;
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

static void UpdatePlayer(Game *g, const Input *in, float dt) {
    Body *b = &g->player;
    /* a dig pressed mid-step is remembered until the digger is square on a tile */
    if (in->digL) { g->digWant = -1; g->digWantTime = 0.3f; }
    if (in->digR) { g->digWant = 1; g->digWantTime = 0.3f; }
    if (g->digWantTime > 0) g->digWantTime -= dt;
    else g->digWant = 0;
    if (g->digBusy > 0) {
        g->digBusy -= dt;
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
            PlayerDecide(g, in);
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
            PlayerArrive(g);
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

/* Where to step next: the first step of the shortest way to the digger. If there is no way, head
   for the reachable tile nearest the digger's row, then its column. Open holes are not seen. */
static void Think(const Game *g, const Guard *gd, int *odx, int *ody) {
    static short dist[ROWS][COLS];
    static signed char first[ROWS][COLS][2];
    static short queue[ROWS * COLS][2];
    memset(dist, -1, sizeof dist);
    int px = g->player.x, py = g->player.y;
    if (py < 0) py = 0;
    int sx = gd->b.x, sy = gd->b.y;
    int head = 0, tail = 0;
    dist[sy][sx] = 0;
    first[sy][sx][0] = first[sy][sx][1] = 0;
    queue[tail][0] = (short)sx;
    queue[tail++][1] = (short)sy;
    int bx = sx, by = sy, bestScore = abs(sy - py) * 4 + abs(sx - px);
    while (head < tail) {
        int x = queue[head][0], y = queue[head++][1];
        if (x == px && y == py) { bx = x; by = y; break; }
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
            int score = abs(ny - py) * 4 + abs(nx - px);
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
    if (g->tile[y][x] == T_EARTH && g->hole[y][x] > 0) {    /* into a hole: stuck, and the turnip pops out */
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
        /* climb out towards the digger, unless the digger is standing on its head */
        const Body *p = &g->player;
        bool onHead = (p->x == b->x && p->y == b->y - 1) || (p->x + p->dx == b->x && p->y + p->dy == b->y - 1);
        int side = p->x >= b->x ? 1 : -1;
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
    const Body *p = &g->player;
    if ((p->x == x && p->y == y && p->t <= 0.5f) || (p->x + p->dx == x && p->y + p->dy == y && p->t > 0.5f))
        Die(g, "Buried alive");
    for (int i = 0; i < g->numGuards; i++) {
        Guard *gd = &g->guards[i];
        if (!Active(gd)) continue;
        bool in = gd->trapped && gd->b.x == x && gd->b.y == y;
        bool entering = (gd->b.dx || gd->b.dy) && gd->b.x + gd->b.dx == x && gd->b.y + gd->b.dy == y;
        if (in || entering) KillGuard(g, gd);
    }
}

void game_update(Game *g, const Input *in, float dt) {
    g->time += dt;
    g->stateTime += dt;
    if (g->state == ST_READY) {         /* the level waits for the first key */
        if (!(in->dx || in->dy || in->digL || in->digR)) return;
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

    if (in->giveUp) { Die(g, "Gave up"); return; }

    for (int y = 0; y < ROWS; y++)
        for (int x = 0; x < COLS; x++)
            if (g->hole[y][x] > 0 && (g->hole[y][x] -= dt) <= 0) {
                g->hole[y][x] = 0;
                CloseHole(g, x, y);
            }
    if (g->state != ST_PLAY) return;

    UpdatePlayer(g, in, dt);
    Ease(&g->player, dt);
    if (g->state != ST_PLAY) return;
    for (int i = 0; i < g->numGuards; i++) {
        UpdateGuard(g, &g->guards[i], dt);
        Ease(&g->guards[i].b, dt);
    }

    /* a stoat's touch is the end; standing on a trapped one's head is a whole tile away and safe */
    const Body *p = &g->player;
    float px = p->x + p->dx * p->t, py = p->y + p->dy * p->t;
    for (int i = 0; i < g->numGuards; i++) {
        const Guard *gd = &g->guards[i];
        if (!Active(gd)) continue;
        float gx = gd->b.x + gd->b.dx * gd->b.t, gy = gd->b.y + gd->b.dy * gd->b.t;
        if (fabsf(px - gx) < 0.6f && fabsf(py - gy) < 0.6f) Die(g, "Caught by a stoat");
    }
}
