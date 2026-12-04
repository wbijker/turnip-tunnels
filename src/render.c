#include "game.h"
#include "rlgl.h"
#include <math.h>

/* ---------- drawing ----------
   Everything is drawn from shapes; there are no image files. */

#define C_BACK_TOP  (Color){ 24, 17, 14, 255 }
#define C_BACK_LOW  (Color){ 40, 27, 20, 255 }
#define C_EARTH     (Color){ 141, 92, 54, 255 }
#define C_EARTH_DK  (Color){ 108, 68, 40, 255 }
#define C_EARTH_LT  (Color){ 168, 116, 72, 255 }
#define C_GRASS     (Color){ 104, 168, 74, 255 }
#define C_GRASS_DK  (Color){ 72, 128, 58, 255 }
#define C_GRASS_LT  (Color){ 150, 204, 96, 255 }
#define C_FLOWER    (Color){ 250, 214, 96, 255 }
#define C_ROCK      (Color){ 96, 100, 112, 255 }
#define C_ROCK_LT   (Color){ 134, 138, 150, 255 }
#define C_ROCK_DK   (Color){ 66, 68, 80, 255 }
#define C_ROOT      (Color){ 206, 168, 112, 255 }
#define C_EXIT      (Color){ 255, 214, 92, 255 }
#define C_VINE      (Color){ 88, 156, 76, 255 }
#define C_LEAF      (Color){ 120, 190, 90, 255 }
#define C_TURNIP    (Color){ 244, 236, 240, 255 }
#define C_PURPLE    (Color){ 176, 84, 176, 255 }
#define C_SKIN      (Color){ 232, 184, 142, 255 }
#define C_HAIR      (Color){ 92, 58, 36, 255 }
#define C_SHIRT     (Color){ 72, 152, 224, 255 }
#define C_SHIRT_2   (Color){ 232, 112, 64, 255 }
#define C_TROUSERS  (Color){ 208, 196, 164, 255 }
#define C_BOOT      (Color){ 150, 96, 58, 255 }
#define C_HELMET    (Color){ 250, 204, 48, 255 }
#define C_STOAT     (Color){ 244, 236, 218, 255 }
#define C_STOAT_DK  (Color){ 60, 44, 40, 255 }
#define C_INK       (Color){ 20, 14, 10, 255 }

static unsigned Hash(int x, int y, int k) {
    unsigned h = (unsigned)x * 73856093u ^ (unsigned)y * 19349663u ^ (unsigned)k * 83492791u;
    h ^= h >> 13;
    h *= 0x5bd1e995u;
    return h ^ (h >> 15);
}

static void Centered(const char *text, int cx, int y, int size, Color c) {
    DrawText(text, cx - MeasureText(text, size) / 2, y, size, c);
}

static bool LooksSolid(const Game *g, int x, int y) {
    if (y < 0 || x < 0 || x >= COLS) return false;
    int t = g->tile[y][x];
    return t == T_EARTH || t == T_ROCK;
}

/* A height from 0 to `range` for one 4-pixel column of the world, eased against its neighbours so
   an edge made of them rolls rather than jitters. Columns are counted across the whole level, so
   the edge carries on unbroken from one tile into the next. */
static int Wobble(int col, int row, int k, int range) {
    unsigned a = Hash(col - 1, row, k) % 1000, b = Hash(col, row, k) % 1000, c = Hash(col + 1, row, k) % 1000;
    return (int)((a + 2 * b + c) * (range + 1) / 4000);
}

static void DrawEarth(const Game *g, int tx, int ty) {
    int px = tx * TILE, py = ty * TILE;
    bool open = ty + 1 < ROWS && !LooksSolid(g, tx, ty + 1);       /* nothing underneath: a ragged underside */
    DrawRectangle(px, py, TILE, TILE - 5, C_EARTH);
    for (int i = 0; i < TILE / 4; i++) {
        int col = tx * (TILE / 4) + i, cx = px + i * 4;
        if (open) {
            /* the earth ends unevenly, darker towards the edge */
            int end = TILE - 5 + Wobble(col, ty, 40, 5), dark = 3 + Wobble(col, ty, 41, 3);
            DrawRectangle(cx, py + TILE - 5, 4, end - (TILE - 5), C_EARTH);
            DrawRectangle(cx, py + end - dark, 4, dark, C_EARTH_DK);
        } else {
            /* a seam of darker earth wandering along the foot of the tile */
            int top = TILE - 8 + Wobble(col, ty, 42, 4);
            DrawRectangle(cx, py + TILE - 5, 4, 5, C_EARTH);
            DrawRectangle(cx, py + top, 4, 2 + Wobble(col, ty, 43, 1), C_EARTH_DK);
        }
    }
    for (int k = 0; k < 6; k++) {
        unsigned h = Hash(tx, ty, k);
        int sx = px + 3 + (int)(h % 32), sy = py + 8 + (int)((h >> 8) % 20), s = 2 + (int)((h >> 16) % 3);
        DrawRectangle(sx, sy, s, s, k % 2 ? C_EARTH_LT : C_EARTH_DK);
    }
    if (open)
        for (int k = 0; k < 2; k++) {       /* a rootlet or two hanging out of it */
            unsigned h = Hash(tx, ty, 50 + k);
            if (h % 3 == 0) continue;
            float rx = px + 4 + (h >> 4) % 32, len = 4 + (h >> 12) % 6, bend = (int)((h >> 20) % 5) - 2;
            DrawLineEx((Vector2){ rx, py + TILE - 3 }, (Vector2){ rx + bend, py + TILE + len }, 1.5f, C_EARTH_DK);
        }
    if (!LooksSolid(g, tx, ty - 1)) {
        /* turf of uneven depth, shaded where it meets the earth */
        for (int i = 0; i < TILE / 4; i++) {
            int col = tx * (TILE / 4) + i, deep = 4 + Wobble(col, ty, 30, 4);
            DrawRectangle(px + i * 4, py, 4, deep, C_GRASS);
            DrawRectangle(px + i * 4, py + deep - 1, 4, 1, C_GRASS_DK);
        }
        /* blades standing up out of it, a few of them catching the light */
        for (int k = 0; k < 7; k++) {
            unsigned h = Hash(tx, ty, 20 + k);
            float bx = px + 1 + h % 35, tall = 3 + (h >> 8) % 5, lean = (int)((h >> 14) % 5) - 2;
            DrawTriangle((Vector2){ bx, py + 1 }, (Vector2){ bx + 3, py + 1 }, (Vector2){ bx + 1.5f + lean, py - tall },
                         (h >> 18) % 3 == 0 ? C_GRASS_LT : C_GRASS);
        }
        unsigned h = Hash(tx, ty, 29);
        if (h % 6 == 0) {                   /* now and then a small flower */
            float fx = px + 5 + (h >> 4) % 30;
            DrawLineEx((Vector2){ fx, py + 1 }, (Vector2){ fx, py - 5 }, 1.5f, C_GRASS_DK);
            DrawCircleV((Vector2){ fx, py - 6 }, 2, (h >> 10) % 2 ? C_FLOWER : WHITE);
        }
    }
}

/* A dug hole, with `left` seconds to go. The ground breaks away a strip at a time rather than
   sinking as one slab, each strip starting when it likes; in its last moments the hole fills
   again from the bottom, heaped unevenly. The walls left standing are ragged. A hole drilled in
   rock is the same in grey, and takes as long to open as the drilling does. */
static void DrawHole(int tx, int ty, float left, bool rock) {
    int px = tx * TILE, py = ty * TILE;
    Color fill = rock ? C_ROCK : C_EARTH, dark = rock ? C_ROCK_DK : C_EARTH_DK, light = rock ? C_ROCK_LT : C_EARTH_LT;
    float opening = (HOLE_TIME - left) / (rock ? DRILL_TIME : DIG_TIME), closing = 1 - left / 1.5f;
    for (int i = 0; i < TILE / 4; i++) {
        int col = tx * (TILE / 4) + i;
        float late = (Hash(col, ty, 60) % 100) / 100.0f * 0.5f;         /* how long this strip holds out */
        float f = 1 - (opening - late) / 0.5f;
        if (f > 1) f = 1;
        int hgt = (int)(f * f * TILE);
        if (opening < 1 && f > 0 && hgt > 0) {
            DrawRectangle(px + i * 4, py + TILE - hgt, 4, hgt, fill);
            if (f > 0.75f && !rock) DrawRectangle(px + i * 4, py + TILE - hgt, 4, hgt < 4 ? hgt : 4, C_GRASS);     /* its turf goes down with it */
            else DrawRectangle(px + i * 4, py + TILE - hgt, 4, hgt < 2 ? hgt : 2, light);
        }
        if (closing > 0) {
            int heap = (int)(closing * (TILE + 6)) - 6 + Wobble(col, ty, 61, 6);
            if (heap > TILE) heap = TILE;
            if (heap > 0) {
                DrawRectangle(px + i * 4, py + TILE - heap, 4, heap, dark);
                DrawRectangle(px + i * 4, py + TILE - heap, 4, heap < 2 ? heap : 2, fill);
            }
        }
    }
    for (int j = 0; j < TILE / 4; j++) {
        DrawRectangle(px, py + j * 4, 1 + Wobble(j, tx * 31 + ty, 62, 4), 4, dark);
        int w = 1 + Wobble(j, tx * 31 + ty, 63, 4);
        DrawRectangle(px + TILE - w, py + j * 4, w, 4, dark);
    }
}

/* Soil thrown up as a hole is dug, `age` seconds ago: clods that rise, spread and drop back. From
   earth they leave together as the spade goes in; from rock, chips and sparks fly for as long as
   the drill runs. */
#define CLOD_LIFE 0.42f
#define CLOD_TIME (DRILL_TIME + CLOD_LIFE)
static void DrawClods(int tx, int ty, float age, bool rock) {
    for (int k = 0; k < (rock ? 14 : 8); k++) {
        float t = age - (rock ? k * DRILL_TIME / 14 : DIG_TIME * 0.45f);
        if (t < 0 || t > CLOD_LIFE) continue;
        unsigned h = Hash(tx, ty, 70 + k);
        float vx = (int)(h % 141) - 70, vy = -70 - (float)((h >> 8) % 90), size = 1.5f + (h >> 16) % 3 * 0.8f;
        float x = tx * TILE + 20 + (int)((h >> 20) % 21) - 10 + vx * t, y = ty * TILE + 4 + vy * t + 340 * t * t;
        float fade = 1 - t / CLOD_LIFE;
        Color c = rock ? (k % 3 == 0 ? C_HELMET : k % 2 ? C_ROCK_LT : C_ROCK) : k % 4 == 0 ? C_GRASS : k % 2 ? C_EARTH_LT : C_EARTH;
        DrawCircleV((Vector2){ x, y }, (rock ? 0.7f : 1) * size * (0.5f + 0.5f * fade), Fade(c, fade));
    }
}

/* ---------- things to pick up ---------- */
#define C_DRILL     (Color){ 214, 74, 58, 255 }
#define C_WOOD      (Color){ 222, 178, 108, 255 }
#define C_WOOD_DK   (Color){ 166, 118, 66, 255 }

/* A drill pointing right, about 22 wide at scale 1; (cx, cy) is the middle of its body. */
static void DrawDrill(float cx, float cy, float s) {
    DrawRectangleRec((Rectangle){ cx - 3 * s, cy + 2 * s, 4 * s, 7 * s }, C_INK);              /* grip */
    DrawRectangleRounded((Rectangle){ cx - 7 * s, cy - 4 * s, 13 * s, 8 * s }, 0.5f, 4, C_DRILL);
    DrawRectangleRec((Rectangle){ cx + 6 * s, cy - 2.5f * s, 3 * s, 5 * s }, C_ROCK_DK);       /* chuck */
    DrawTriangle((Vector2){ cx + 9 * s, cy - 1.5f * s }, (Vector2){ cx + 9 * s, cy + 1.5f * s }, (Vector2){ cx + 16 * s, cy }, C_ROCK_LT);
}

/* A bundle of planks, about 22 wide at scale 1, lying on (cx, bottom). */
static void DrawWood(float cx, float bottom, float s) {
    for (int k = 0; k < 3; k++) {
        float x = cx - 11 * s + (k == 1 ? 2 * s : 0), y = bottom - (k + 1) * 4 * s;
        DrawRectangleRec((Rectangle){ x, y, 20 * s, 3.4f * s }, k == 1 ? C_WOOD_DK : C_WOOD);
        DrawRectangleRec((Rectangle){ x + 20 * s - 2 * s, y, 2 * s, 3.4f * s }, C_ROOT);       /* the sawn end */
    }
    DrawRectangleRec((Rectangle){ cx - 2 * s, bottom - 12.6f * s, 2 * s, 12.6f * s }, C_INK);  /* the cord round them */
}

/* A piece of ladder a digger has put up: paler than a root, with the nail heads showing. */
static void DrawBuilt(int tx, int ty) {
    int px = tx * TILE, py = ty * TILE;
    DrawRectangle(px + 8, py, 4, TILE, C_WOOD_DK);
    DrawRectangle(px + 28, py, 4, TILE, C_WOOD_DK);
    for (int k = 0; k < 4; k++) {
        DrawRectangle(px + 6, py + 4 + k * 10, 28, 4, C_WOOD);
        DrawRectangle(px + 9, py + 5 + k * 10, 2, 2, C_INK);
        DrawRectangle(px + 29, py + 5 + k * 10, 2, 2, C_INK);
    }
}

static void DrawRock(int tx, int ty) {
    int px = tx * TILE, py = ty * TILE;
    DrawRectangle(px, py, TILE, TILE, C_ROCK_DK);
    DrawRectangleRounded((Rectangle){ px + 1, py + 1, TILE - 2, TILE - 2 }, 0.3f, 6, C_ROCK);
    DrawRectangleRounded((Rectangle){ px + 4, py + 4, TILE - 16, 6 }, 0.9f, 6, C_ROCK_LT);
    unsigned h = Hash(tx, ty, 3);
    int cx = px + 8 + (int)(h % 20), cy = py + 16 + (int)((h >> 8) % 12);
    DrawLineEx((Vector2){ cx, cy }, (Vector2){ cx + 7, cy + 5 }, 2, C_ROCK_DK);
    DrawLineEx((Vector2){ cx + 7, cy + 5 }, (Vector2){ cx + 5, cy + 11 }, 2, C_ROCK_DK);
}

static void DrawLadder(int tx, int ty, Color c) {
    int px = tx * TILE, py = ty * TILE;
    DrawRectangle(px + 8, py, 4, TILE, c);
    DrawRectangle(px + 28, py, 4, TILE, c);
    for (int k = 0; k < 4; k++) DrawRectangle(px + 8, py + 4 + k * 10, 24, 3, c);
}

static void DrawVine(int tx, int ty) {
    int px = tx * TILE, py = ty * TILE;
    DrawRectangle(px, py + 6, TILE, 3, C_VINE);
    for (int k = 0; k < 3; k++) {
        int lx = px + 5 + (int)(Hash(tx, ty, k) % 30);
        DrawEllipse(lx, py + 12, 2.5f, 4, C_LEAF);
    }
}

static void DrawTurnip(float cx, float cy, float s) {      /* centre of the bulb, scale */
    DrawEllipse((int)(cx - 5 * s), (int)(cy - 13 * s), 3 * s, 6 * s, C_VINE);
    DrawEllipse((int)(cx + 5 * s), (int)(cy - 13 * s), 3 * s, 6 * s, C_VINE);
    DrawEllipse((int)cx, (int)(cy - 15 * s), 3 * s, 7 * s, C_LEAF);
    DrawTriangle((Vector2){ cx - 5 * s, cy + 6 * s }, (Vector2){ cx, cy + 14 * s }, (Vector2){ cx + 5 * s, cy + 6 * s }, C_TURNIP);
    DrawCircleV((Vector2){ cx, cy }, 9 * s, C_PURPLE);
    DrawCircleV((Vector2){ cx, cy + 3 * s }, 7.5f * s, C_TURNIP);
    DrawCircleV((Vector2){ cx - 3 * s, cy + 1 * s }, 1.6f * s, WHITE);
}

/* how the body is held */
enum { POSE_WALK, POSE_HANG, POSE_FALL, POSE_DIG, POSE_TRAPPED, POSE_CLIMB, POSE_DRILL, POSE_BUILD };

/* An arm or a leg: two straight pieces from `from`, each at an angle measured from straight down
   (positive is forwards, the way the man faces). Returns where the hand or foot ends up. */
static Vector2 Limb(Vector2 from, float a1, float len1, float a2, float len2, int face, float thick, Color upper, Color lower) {
    Vector2 mid = { from.x + sinf(a1) * len1 * face, from.y + cosf(a1) * len1 };
    Vector2 end = { mid.x + sinf(a2) * len2 * face, mid.y + cosf(a2) * len2 };
    DrawLineEx(from, mid, thick, upper);
    DrawCircleV(mid, thick / 2, upper);
    DrawLineEx(mid, end, thick, lower);
    DrawCircleV(end, thick / 2, lower);
    return end;
}

static void Boot(Vector2 foot, int face, Color c) {
    DrawCircleV(foot, 2.4f, c);
    DrawLineEx(foot, (Vector2){ foot.x + face * 3.5f, foot.y + 0.6f }, 3.6f, c);
}

/* The ground the man covers in one full walk cycle (both steps), in pixels. A planted foot sweeps
   back over about 45 in a cycle (twice the reach of the leg in DrawMan), which is the value at
   which the feet grip exactly; it is set a little higher for a calmer, unhurried stride. */
#define WALK_CYCLE_PX 56.0f

/* The digger: a man in a hard hat. `anim` counts tiles travelled; walking, one cycle of the legs
   covers WALK_CYCLE_PX of ground. `run` is 0 standing still and 1 at full stride, so he eases in
   and out of the run. `dig` is how far through a dig he is, 0 to 1. The second digger (`who` 1)
   wears an orange shirt. */
static void DrawMan(float x, float y, int face, float anim, float run, int pose, float dig, float alpha, int who) {
    Color skin = Fade(C_SKIN, alpha), shirt = Fade(who ? C_SHIRT_2 : C_SHIRT, alpha), legs = Fade(C_TROUSERS, alpha), boot = Fade(C_BOOT, alpha);
    Color hat = Fade(C_HELMET, alpha), ink = Fade(C_INK, alpha);
    float ph = anim * 2 * PI;
    if (pose == POSE_WALK) ph *= TILE / WALK_CYCLE_PX;
    float s = sinf(ph);
    float cx = x + TILE / 2;
    bool back = pose == POSE_CLIMB;     /* on a root he is seen from behind */
    float bob = 0, lean = 0, drop = 0;
    if (pose == POSE_WALK) { bob = -fabsf(s) * 1.6f * run; lean = face * 1.6f * run; }
    if (pose == POSE_HANG) drop = 4;
    Vector2 grip = { 0 }, tip = { 0 }, along = { 0 };       /* the spade: top of the handle, point of the blade, and the way it points */
    if (pose == POSE_DIG) {
        /* Three beats: the spade is lifted, driven into the earth diagonally below, and levered
           back with the soil on it. Each row is where the handle's top and the blade's point are,
           forwards and down from the middle of his tile. */
        static const float KEY[4][4] = { { 6, 15, 18, 35 }, { 2, 8, 15, 28 }, { 10, 20, 23, 44 }, { 5, 21, 24, 36 } };
        float at = dig < 0.25f ? dig * 4 : dig < 0.5f ? 1 + (dig - 0.25f) * 4 : 2 + (dig - 0.5f) * 2;
        int k = at >= 3 ? 2 : (int)at;
        float f = at - k;
        f = k == 1 ? f * f : f * f * (3 - 2 * f);           /* the drive gathers speed; the lift and the lever ease */
        float v[4];
        for (int i = 0; i < 4; i++) v[i] = KEY[k][i] + (KEY[k + 1][i] - KEY[k][i]) * f;
        grip = (Vector2){ cx + face * v[0], y + v[1] };
        tip = (Vector2){ cx + face * v[2], y + v[3] };
        float len = hypotf(tip.x - grip.x, tip.y - grip.y);
        along = (Vector2){ (tip.x - grip.x) / len, (tip.y - grip.y) / len };
        float drive = k == 0 ? 0 : k == 1 ? f : 1 - 0.5f * f;       /* how far his weight is on it */
        lean = face * (1 + 4 * drive);
        drop = 2 * drive;
    }
    if (pose == POSE_DRILL) {           /* braced over the drill as it shudders its way down into the rock */
        float shake = sinf(dig * 150) * 0.7f;
        grip = (Vector2){ cx + face * 9 + shake, y + 24 + dig * 2 };
        tip = (Vector2){ cx + face * (20 + dig * 2) + shake, y + 39 + dig * 5 };
        float len = hypotf(tip.x - grip.x, tip.y - grip.y);
        along = (Vector2){ (tip.x - grip.x) / len, (tip.y - grip.y) / len };
        lean = face * 4;
        drop = 1.5f + dig;
    }
    Vector2 hip = { cx, y + 23 + bob + drop };
    Vector2 neck = { cx + lean, y + 13 + bob + drop };
    Vector2 head = { cx + lean * 1.4f, y + 7.5f + bob + drop };

    /* each side in turn: the far arm and leg go behind the body, the near ones in front */
    for (int side = 0; side < 2; side++) {
        float p = ph + side * PI, sp = sinf(p), cp = cosf(p);
        float sgn = side ? 1 : -1;
        if (side == 1) DrawLineEx(neck, hip, 9.5f, shirt);     /* the body goes between the two sides */
        Vector2 foot;
        if (pose == POSE_WALK) {
            float thigh = 0.85f * sp * run, knee = (0.12f + 1.05f * (cp > 0 ? cp : 0)) * run;
            foot = Limb(hip, thigh, 7, thigh - knee, 8, face, 5.2f, legs, legs);
            float upper = -0.9f * sp * run;
            Limb((Vector2){ neck.x, neck.y + 2 }, upper, 5.5f, upper + 0.25f + 0.95f * run, 5.5f, face, 4.0f, shirt, skin);
        } else if (pose == POSE_CLIMB) {    /* hand over hand, foot over foot */
            foot = Limb((Vector2){ hip.x + sgn * 2, hip.y }, sgn * 0.5f, 7, -sgn * 0.1f, 6 - 2.5f * sp, 1, 5.2f, legs, legs);
            Limb((Vector2){ neck.x + sgn * 3, neck.y + 2 }, sgn * 1.9f, 5, PI - sgn * 0.2f, 5.5f + 2.5f * sp, 1, 4.0f, shirt, skin);
        } else if (pose == POSE_HANG) {     /* both hands on the vine, legs swinging */
            float swing = 0.3f * sp;
            foot = Limb(hip, swing, 7, swing - 0.25f, 7, face, 5.2f, legs, legs);
            Vector2 sh = { neck.x + sgn * 3, neck.y + 2 };
            Vector2 hand = { cx + sgn * 9 + sp * 2.5f, y + 7 };
            DrawLineEx(sh, hand, 4.0f, shirt);
            DrawCircleV(hand, 2.2f, skin);
        } else if (pose == POSE_FALL) {     /* arms up, legs apart */
            float kick = sgn * 0.45f + 0.15f * sinf(ph * 3 + side);
            foot = Limb(hip, kick, 7, kick * 0.6f, 8, 1, 5.2f, legs, legs);
            Limb((Vector2){ neck.x + sgn * 3, neck.y + 2 }, sgn * 2.3f, 5.5f, sgn * 2.8f, 5.5f, 1, 4.0f, shirt, skin);
        } else if (pose == POSE_BUILD) {    /* one hand steadies the plank, the other swings the hammer twice */
            foot = Limb(hip, sgn * 0.2f, 7, sgn * 0.1f, 8, face, 5.2f, legs, legs);
            float swing = side ? 2.5f - 1.5f * fabsf(sinf(dig * 2 * PI)) : 1.5f;
            Vector2 hand = Limb((Vector2){ neck.x, neck.y + 2 }, swing - 0.3f, 5.5f, swing + 0.2f, 5.5f, face, 4.0f, shirt, skin);
            if (side) {
                Vector2 dir = { sinf(swing + 0.2f) * face, cosf(swing + 0.2f) }, head = { hand.x + dir.x * 7, hand.y + dir.y * 7 };
                DrawLineEx(hand, head, 2.0f, Fade(C_ROOT, alpha));
                DrawLineEx((Vector2){ head.x - dir.y * 3.5f, head.y + dir.x * 3.5f }, (Vector2){ head.x + dir.y * 3.5f, head.y - dir.x * 3.5f }, 4.5f, Fade(C_ROCK_DK, alpha));
            }
        } else {                            /* digging or drilling: feet planted and knees giving, both hands on the tool */
            Vector2 knee = { hip.x + sgn * 3.5f + face * 1.5f, y + 31 + drop * 0.5f };
            foot = (Vector2){ cx + sgn * 5, y + 38 };
            DrawLineEx(hip, knee, 5.2f, legs);
            DrawCircleV(knee, 2.6f, legs);
            DrawLineEx(knee, foot, 5.2f, legs);
            Vector2 sh = { neck.x, neck.y + 2 };
            Vector2 hand = { grip.x + along.x * side * 7, grip.y + along.y * side * 7 };
            if (pose == POSE_DRILL) hand = (Vector2){ grip.x - along.y * (side ? 4 : -4), grip.y + along.x * (side ? 4 : -4) };
            Vector2 elbow = { (sh.x + hand.x) / 2 - face * 1.5f, (sh.y + hand.y) / 2 + 2.5f };
            DrawLineEx(sh, elbow, 4.0f, shirt);
            DrawCircleV(elbow, 2.0f, shirt);
            DrawLineEx(elbow, hand, 4.0f, skin);
        }
        Boot(foot, back || pose == POSE_FALL ? (int)sgn : face, boot);
    }
    if (pose == POSE_DIG) {             /* the spade: a shaft, a steel blade in line with it, and his hands over the shaft */
        Vector2 neckOf = { tip.x - along.x * 9, tip.y - along.y * 9 }, across = { -along.y * 3.6f, along.x * 3.6f };
        Vector2 a = { neckOf.x + across.x, neckOf.y + across.y }, b = { neckOf.x - across.x, neckOf.y - across.y };
        Vector2 c = { a.x + along.x * 5, a.y + along.y * 5 }, d = { b.x + along.x * 5, b.y + along.y * 5 };
        DrawLineEx(grip, neckOf, 2.6f, Fade(C_ROOT, alpha));
        DrawLineEx((Vector2){ grip.x - across.x * 0.7f, grip.y - across.y * 0.7f }, (Vector2){ grip.x + across.x * 0.7f, grip.y + across.y * 0.7f }, 2.6f, Fade(C_ROOT, alpha));
        Color steel = Fade(C_ROCK_LT, alpha);
        DrawTriangle(a, b, c, steel);
        DrawTriangle(b, d, c, steel);
        DrawTriangle(c, d, tip, steel);
        if (dig > 0.5f) {               /* soil on the blade as it comes back up */
            DrawCircleV((Vector2){ neckOf.x + along.x * 4, neckOf.y + along.y * 4 - 2 }, 3.4f, Fade(C_EARTH, alpha));
            DrawCircleV((Vector2){ neckOf.x + along.x * 1 - face, neckOf.y + along.y * 1 - 3 }, 2.2f, Fade(C_EARTH_DK, alpha));
        }
        for (int side = 0; side < 2; side++) DrawCircleV((Vector2){ grip.x + along.x * side * 7, grip.y + along.y * side * 7 }, 2.2f, skin);
    }
    if (pose == POSE_DRILL) {           /* the drill: a handle across the top, the body, and a bit that is half into the rock */
        Vector2 across = { -along.y, along.x }, nose = { grip.x + along.x * 10, grip.y + along.y * 10 };
        DrawLineEx(nose, tip, 2.4f, Fade(C_ROCK_LT, alpha));
        DrawLineEx((Vector2){ grip.x - across.x * 5, grip.y - across.y * 5 }, (Vector2){ grip.x + across.x * 5, grip.y + across.y * 5 }, 3.0f, ink);
        DrawLineEx(grip, nose, 7.5f, Fade(C_DRILL, alpha));
        DrawLineEx((Vector2){ nose.x - along.x, nose.y - along.y }, (Vector2){ nose.x + along.x * 2, nose.y + along.y * 2 }, 5.0f, Fade(C_ROCK_DK, alpha));
        for (int side = 0; side < 2; side++) DrawCircleV((Vector2){ grip.x + across.x * (side ? 4 : -4), grip.y + across.y * (side ? 4 : -4) }, 2.2f, skin);
    }

    /* head and hard hat with a lamp */
    DrawCircleV(head, 5.6f, skin);
    if (back) DrawCircleSector(head, 5.6f, 0, 180, 10, Fade(C_HAIR, alpha));
    else {
        DrawCircleV((Vector2){ head.x + face * 5.4f, head.y + 1.2f }, 1.5f, skin);      /* nose */
        DrawCircleV((Vector2){ head.x + face * 2.4f, head.y - 0.2f }, 1.1f, ink);
        DrawRectangleRec((Rectangle){ head.x - (face > 0 ? 5.6f : 2.2f), head.y + 0.5f, 3.4f, 3 }, Fade(C_HAIR, alpha));   /* hair at the back */
    }
    DrawCircleSector((Vector2){ head.x, head.y - 1.5f }, 6.4f, 180, 360, 12, hat);
    if (back) DrawRectangleRec((Rectangle){ head.x - 7, head.y - 2.2f, 14, 2.2f }, hat);
    else {
        DrawRectangleRec((Rectangle){ head.x - (face > 0 ? 6.4f : 9.2f), head.y - 2.2f, 15.6f, 2.2f }, hat);
        DrawCircleV((Vector2){ head.x + face * 5.2f, head.y - 5 }, 1.9f, Fade(WHITE, alpha));
    }
}

static void DrawStoat(float x, float y, int face, float anim, int pose, bool gold, float alpha) {
    float cx = x + TILE / 2;
    float swing = sinf(anim * PI) * 4;
    if (pose == POSE_TRAPPED) cx += sinf(anim * 2) * 2;
    Color body = Fade(C_STOAT, alpha), dark = Fade(C_STOAT_DK, alpha);
    /* tail with a dark tip */
    DrawLineEx((Vector2){ cx - face * 6, y + 30 }, (Vector2){ cx - face * 15, y + 22 }, 4, body);
    DrawLineEx((Vector2){ cx - face * 13, y + 24 }, (Vector2){ cx - face * 17, y + 19 }, 4, dark);
    DrawRectangleRounded((Rectangle){ cx - 7 + swing, y + 34, 6, 6 }, 0.6f, 4, dark);
    DrawRectangleRounded((Rectangle){ cx + 1 - swing, y + 34, 6, 6 }, 0.6f, 4, dark);
    if (pose == POSE_HANG || pose == POSE_FALL || pose == POSE_TRAPPED) {
        DrawLineEx((Vector2){ cx - 6, y + 20 }, (Vector2){ cx - 9, y + 5 }, 4, body);
        DrawLineEx((Vector2){ cx + 6, y + 20 }, (Vector2){ cx + 9, y + 5 }, 4, body);
    }
    DrawRectangleRounded((Rectangle){ cx - 7, y + 14, 14, 22 }, 0.7f, 6, body);
    DrawCircleV((Vector2){ cx - 5, y + 4 }, 3, body);
    DrawCircleV((Vector2){ cx + 5, y + 4 }, 3, body);
    DrawCircleV((Vector2){ cx, y + 10 }, 7.5f, body);
    DrawCircleV((Vector2){ cx + face * 3, y + 9 }, 2, Fade((Color){ 224, 52, 52, 255 }, alpha));
    DrawCircleV((Vector2){ cx + face * 7, y + 12 }, 1.8f, dark);
    DrawRectangle((int)(cx - 7), (int)(y + 19), 14, 4, Fade((Color){ 200, 60, 60, 255 }, alpha));      /* scarf */
    if (gold) DrawTurnip(cx - face * 2, y + 27, 0.55f);
}

/* Every pose side by side, enlarged: ./tunnels --poses name.png */
void render_poses(void) {
    static const int poses[] = { POSE_WALK, POSE_WALK, POSE_WALK, POSE_WALK, POSE_WALK, POSE_WALK, POSE_WALK, POSE_WALK, POSE_WALK,
                                 POSE_CLIMB, POSE_HANG, POSE_FALL, POSE_DIG, POSE_DIG, POSE_DRILL, POSE_BUILD };
    ClearBackground(C_BACK_LOW);
    rlPushMatrix();
    rlScalef(4, 4, 1);
    for (int i = 0; i < 16; i++) {
        float x = 4 + (i % 8) * 39, y = 8 + (i / 8) * 80;
        DrawRectangle((int)x, (int)y + 40, 36, 3, C_GRASS);
        float anim = i < 8 ? i / 16.0f : i * 0.27f;
        DrawMan(x, y, 1, anim, i == 8 ? 0 : 1, poses[i], i == 12 ? 0.25f : i == 15 ? 0.15f : 0.6f, 1, 0);
    }
    rlPopMatrix();
}

static int PoseOf(const Game *g, const Body *b) {
    if (b->falling) return POSE_FALL;
    if (b->y >= 0 && game_tile(g, b->x, b->y, false) == T_VINE && !b->dy) return POSE_HANG;
    if (b->dy || (b->y >= 0 && game_tile(g, b->x, b->y, false) == T_ROOT && !b->dx)) return POSE_CLIMB;
    return POSE_WALK;
}

void render_world(const Game *g, bool banners, int me) {
    DrawRectangleGradientV(0, 0, SCREEN_W, ROWS * TILE, C_BACK_TOP, C_BACK_LOW);
    for (int k = 0; k < 90; k++) {      /* pebbles in the dark */
        unsigned h = Hash(k, g->level, 99);
        DrawRectangle((int)(h % SCREEN_W), (int)((h >> 12) % (ROWS * TILE)), 3, 2, (Color){ 58, 42, 32, 255 });
    }
    float pulse = 0.5f + 0.5f * sinf(g->time * 5);
    for (int y = 0; y < ROWS; y++)
        for (int x = 0; x < COLS; x++) {
            int px = x * TILE, py = y * TILE;
            switch (g->tile[y][x]) {
            case T_EARTH:
                if (g->hole[y][x] > 0) DrawHole(x, y, g->hole[y][x], false);
                else DrawEarth(g, x, y);
                break;
            case T_ROCK:
                if (g->hole[y][x] > 0) DrawHole(x, y, g->hole[y][x], true);
                else DrawRock(x, y);
                break;
            case T_EMPTY:
                if (g->built[y][x]) DrawBuilt(x, y);
                break;
            case T_ROOT: DrawLadder(x, y, C_ROOT); break;
            case T_VINE: DrawVine(x, y); break;
            case T_HIDDEN:
                if (g->revealed) {
                    DrawRectangle(px + 4, py, TILE - 8, TILE, Fade(C_EXIT, 0.10f + 0.12f * pulse));
                    DrawLadder(x, y, C_EXIT);
                }
                break;
            }
        }
    for (int y = 0; y < ROWS; y++)
        for (int x = 0; x < COLS; x++)
            if (g->hole[y][x] > HOLE_TIME - CLOD_TIME) DrawClods(x, y, HOLE_TIME - g->hole[y][x], g->tile[y][x] == T_ROCK);
    for (int y = 0; y < ROWS; y++)
        for (int x = 0; x < COLS; x++) {
            float lift = sinf(g->time * 3 + x) * 1.5f;      /* tools hover a little, to catch the eye */
            if (g->item[y][x] == ITEM_DRILL) DrawDrill(x * TILE + 18, y * TILE + 27 + lift, 1);
            if (g->item[y][x] == ITEM_WOOD) DrawWood(x * TILE + 21, y * TILE + 38 + lift * 0.5f, 1);
        }
    for (int y = 0; y < ROWS; y++)
        for (int x = 0; x < COLS; x++)
            if (g->gold[y][x]) DrawTurnip(x * TILE + TILE / 2, y * TILE + 25, 1);

    for (int i = 0; i < g->numGuards; i++) {
        const Guard *gd = &g->guards[i];
        const Body *b = &gd->b;
        float alpha = gd->respawn > 0 ? 1 - gd->respawn / 1.2f : 1;
        DrawStoat((b->x + b->dx * b->t) * TILE, (b->y + b->dy * b->t) * TILE, b->face, b->anim,
                  gd->trapped ? POSE_TRAPPED : PoseOf(g, b), gd->hasGold, alpha);
    }

    for (int i = g->numPlayers - 1; i >= 0; i--) {     /* the first digger is drawn on top */
        const Digger *d = &g->players[i];
        const Body *p = &d->b;
        float x = (p->x + p->dx * p->t) * TILE, y = (p->y + p->dy * p->t) * TILE;
        if (g->state == ST_OVER) continue;
        if (g->state == ST_DEAD && (g->deadWho >> i & 1)) {
            float k = g->stateTime / 1.6f;
            if ((int)(g->stateTime * 14) % 2 == 0) DrawMan(x, y, p->face, g->time * 2, 0, POSE_FALL, 0, 1 - k, i);
            for (int s = 0; s < 6; s++) {   /* a puff of soil */
                float a = s * PI / 3 + 0.4f;
                DrawCircleV((Vector2){ x + 20 + cosf(a) * 46 * k, y + 20 + sinf(a) * 46 * k }, 4 * (1 - k), C_EARTH_LT);
            }
            continue;
        }
        static const int actPose[] = { POSE_DIG, POSE_DRILL, POSE_BUILD };
        static const float actTime[] = { DIG_TIME, DRILL_TIME, BUILD_TIME };
        int act = d->act >= 0 && d->act <= ACT_BUILD ? d->act : ACT_DIG;
        int pose = d->digBusy > 0 ? actPose[act] : PoseOf(g, p);
        DrawMan(x, y, pose == POSE_DIG || pose == POSE_DRILL ? d->digDir : p->face, p->anim, p->run, pose, 1 - d->digBusy / actTime[act], 1, i);
        /* before the level starts, a word over each head says whose digger is whose */
        if (banners && g->state == ST_READY && g->numPlayers > 1) {
            const char *tag = me < 0 ? (i ? "2" : "1") : i == me ? "YOU" : "";
            Centered(tag, (int)x + TILE / 2, (int)y - 14, 10, i ? C_SHIRT_2 : C_SHIRT);
        }
    }

    if (!banners) return;
    if (g->state == ST_READY) {
        DrawRectangle(0, 286, SCREEN_W, 68, Fade(BLACK, 0.6f));
        Centered(TextFormat("LEVEL %d   %s", g->level + 1 + g->lap * NUM_LEVELS, LEVELS[g->level].name), SCREEN_W / 2, 296, 30, RAYWHITE);
        Centered("move or dig to begin", SCREEN_W / 2, 332, 10, C_EXIT);
    } else if (g->state == ST_CLEAR) {
        DrawRectangle(0, 286, SCREEN_W, 68, Fade(BLACK, 0.6f));
        Centered("OUT INTO THE DAYLIGHT", SCREEN_W / 2, 296, 30, C_EXIT);
        Centered("+1000 and an extra life", SCREEN_W / 2, 332, 10, RAYWHITE);
    } else if (g->state == ST_DEAD) {
        static const char *why[] = { "", "Buried alive", "Caught by a stoat", "Gave up" };
        Centered(why[g->why & 3], SCREEN_W / 2, 310, 20, RAYWHITE);
    }
}

void render_hud(const Game *g, int best, const char *keys) {
    int y = ROWS * TILE;
    DrawRectangle(0, y, SCREEN_W, SCREEN_H - y, C_INK);
    DrawRectangle(0, y, SCREEN_W, 2, C_EARTH_DK);
    DrawText("SCORE", 24, y + 12, 10, C_ROOT);
    DrawText(TextFormat("%06d", g->score), 24, y + 26, 30, RAYWHITE);
    DrawText("BEST", 180, y + 12, 10, C_ROOT);
    DrawText(TextFormat("%06d", best > g->score ? best : g->score), 180, y + 26, 30, GRAY);

    DrawText("LIVES", 360, y + 12, 10, C_ROOT);
    int shown = g->lives > 8 ? 8 : g->lives;
    for (int i = 0; i < shown; i++) {
        DrawCircleSector((Vector2){ 372 + i * 26, y + 46 }, 10, 180, 360, 12, C_HELMET);
        DrawRectangle(361 + i * 26, y + 45, 22, 3, C_HELMET);
    }
    if (g->lives > 8) DrawText(TextFormat("+%d", g->lives - 8), 362 + 8 * 26, y + 32, 20, C_HELMET);

    /* what each digger carries: holes left in the drill, pieces of ladder left in the wood */
    DrawText("TOOLS", 872, y + 12, 10, C_ROOT);
    for (int i = 0; i < g->numPlayers; i++) {
        const Digger *d = &g->players[i];
        int ty = y + (g->numPlayers > 1 ? 24 + i * 19 : 30);
        Color ink = g->numPlayers > 1 ? (i ? C_SHIRT_2 : C_SHIRT) : RAYWHITE;
        DrawDrill(880, ty + 8, 0.8f);
        DrawText(TextFormat("%d", d->drills), 898, ty, 20, d->drills ? ink : DARKGRAY);
        DrawWood(934, ty + 17, 0.8f);
        DrawText(TextFormat("%d", d->wood), 948, ty, 20, d->wood ? ink : DARKGRAY);
    }

    DrawText("TURNIPS LEFT", 640, y + 12, 10, C_ROOT);
    DrawTurnip(652, y + 44, 0.8f);
    DrawText(g->goldLeft ? TextFormat("%d", g->goldLeft) : "climb out!", 672, y + 28, 30, g->goldLeft ? RAYWHITE : C_EXIT);

    const char *name = TextFormat("LEVEL %d   %s", g->level + 1 + g->lap * NUM_LEVELS, LEVELS[g->level].name);
    DrawText(name, SCREEN_W - 24 - MeasureText(name, 20), y + 30, 20, RAYWHITE);
    Centered(keys, SCREEN_W / 2, y + 64, 10, GRAY);
}

void render_overlay(const char *title, const char *sub) {
    DrawRectangle(0, 0, SCREEN_W, SCREEN_H, Fade(BLACK, 0.6f));
    Centered(title, SCREEN_W / 2, 280, 60, RAYWHITE);
    Centered(sub, SCREEN_W / 2, 360, 20, C_EXIT);
}

void render_menu(int best, int startLevel, const char *notice) {
    DrawRectangle(0, 0, SCREEN_W, SCREEN_H, Fade(BLACK, 0.72f));
    Centered("TURNIP TUNNELS", SCREEN_W / 2, 70, 80, C_EXIT);
    Centered("Dig up every turnip, keep clear of the stoats, and climb out of the top.", SCREEN_W / 2, 164, 20, RAYWHITE);
    DrawTurnip(SCREEN_W / 2 - 420, 110, 3);
    DrawTurnip(SCREEN_W / 2 + 420, 110, 3);

    Centered("ENTER  or  1   dig alone", SCREEN_W / 2, 214, 30, RAYWHITE);
    Centered("2   two diggers at this keyboard          3   host a network game          4   join a network game", SCREEN_W / 2, 258, 20, RAYWHITE);
    Centered(TextFormat("<   start at level %d: %s   >", startLevel + 1, LEVELS[startLevel].name), SCREEN_W / 2, 294, 20, C_ROOT);
    if (notice[0]) Centered(notice, SCREEN_W / 2, 324, 20, C_SHIRT_2);

    static const char *keys[][2] = {
        { "Arrows  or  W A S D", "walk, climb roots, swing along vines; Down lets go of a vine" },
        { "Z  or  Q", "dig the earth below and to the left; rock too, with a drill" },
        { "X  or  E", "dig the earth below and to the right; rock too, with a drill" },
        { "Two at one keyboard", "first: W A S D, Q E dig, C builds.   second: arrows, comma full stop dig, slash builds" },
        { "Space", "build a piece of ladder where you stand (needs wood)" },
        { "R", "stuck? restart the level, at the cost of a life" },
        { "P", "pause" },
        { "M", "sound on or off" },
        { "F", "full screen or a window" },
        { "Esc", "back to this menu; from here, quit" },
        { "Gamepad", "D-pad or stick to move, shoulder buttons or X / B to dig, Y to build" },
    };
    for (int i = 0; i < 11; i++) {
        int y = 356 + i * 25;
        DrawText(keys[i][0], SCREEN_W / 2 - 250 - MeasureText(keys[i][0], 20), y, 20, C_HELMET);
        DrawText(keys[i][1], SCREEN_W / 2 - 220, y, 20, RAYWHITE);
    }
    Centered("Holes close after a few seconds. Do not be in one. A trapped stoat makes a fine bridge.", SCREEN_W / 2, 634, 20, C_LEAF);
    if (best > 0) Centered(TextFormat("best score alone %d", best), SCREEN_W / 2, 668, 20, GRAY);
}

/* ---------- the network screens ---------- */
static void Panel(const char *title) {
    DrawRectangle(0, 0, SCREEN_W, SCREEN_H, Fade(BLACK, 0.78f));
    Centered(title, SCREEN_W / 2, 150, 60, C_EXIT);
}

void render_host(const char *ip, bool failed) {
    Panel("HOST A GAME");
    if (failed) {
        Centered("Could not open the game's network port.", SCREEN_W / 2, 270, 20, C_SHIRT_2);
        Centered("Is another copy of the game already hosting on this machine?", SCREEN_W / 2, 304, 20, RAYWHITE);
    } else {
        Centered(TextFormat("Waiting for the other digger%.*s", (int)(GetTime() * 2) % 4, "..."), SCREEN_W / 2, 250, 20, RAYWHITE);
        Centered("They choose JOIN A NETWORK GAME on the same network and should see this machine listed.", SCREEN_W / 2, 300, 10, RAYWHITE);
        Centered("If they do not, they can type this address:", SCREEN_W / 2, 340, 10, RAYWHITE);
        Centered(ip, SCREEN_W / 2, 362, 40, C_HELMET);
    }
    Centered("Esc to go back", SCREEN_W / 2, 470, 20, GRAY);
}

void render_join(char ips[][16], int count, int sel, const char *typed, const char *status) {
    Panel("JOIN A GAME");
    int x = SCREEN_W / 2 - 290;
    DrawText("GAMES ON THIS NETWORK", x, 236, 10, C_ROOT);
    if (count == 0) DrawText(TextFormat("looking%.*s", (int)(GetTime() * 2) % 4, "..."), x, 258, 20, RAYWHITE);
    for (int i = 0; i < count; i++) {
        if (i == sel && !typed[0]) DrawRectangle(x - 8, 254 + i * 30, 300, 28, C_EARTH_DK);
        DrawText(ips[i], x, 258 + i * 30, 20, RAYWHITE);
    }
    DrawText("OR TYPE THE HOST'S ADDRESS", x, 384, 10, C_ROOT);
    DrawRectangle(x - 8, 402, 300, 32, C_EARTH_DK);
    DrawText(TextFormat("%s%s", typed, fmodf((float)GetTime(), 1.0f) < 0.5f ? "_" : ""), x, 408, 20, C_HELMET);
    if (status[0]) DrawText(status, x + 320, 408, 20, C_SHIRT_2);
    Centered(count > 1 ? "Up and Down to choose, Enter to join, Esc to go back" : "Enter to join, Esc to go back", SCREEN_W / 2, 470, 20, GRAY);
}

/* The app icon: the digger and a turnip underground, 1024px. */
void render_icon(const char *path) {
    const int N = 1024;
    RenderTexture2D rt = LoadRenderTexture(N, N);
    Rectangle tile = { 100, 100, 824, 824 };               /* macOS icon grid: 824px tile on a 1024 canvas */
    BeginTextureMode(rt);
    ClearBackground(BLANK);
    DrawRectangleRounded(tile, 0.45f, 32, C_EARTH);
    BeginScissorMode(0, 0, N, 700);
    DrawRectangleRounded(tile, 0.45f, 32, C_BACK_LOW);
    EndScissorMode();
    DrawRectangle(100, 700, 824, 26, C_GRASS);
    rlPushMatrix();
    rlTranslatef(230, 300, 0);
    rlScalef(10, 10, 1);
    DrawMan(0, 0, 1, 0.07f, 1, POSE_WALK, 0, 1, 0);
    rlPopMatrix();
    DrawTurnip(700, 570, 9);
    EndTextureMode();
    Image img = LoadImageFromTexture(rt.texture);
    ImageFlipVertical(&img);
    ExportImage(img, path);
    UnloadImage(img);
    UnloadRenderTexture(rt);
}
