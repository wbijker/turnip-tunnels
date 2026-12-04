#ifndef GAME_H
#define GAME_H

#include "raylib.h"
#include <stdbool.h>

/* The picture is 1280x720: a 32x16 grid of 40px tiles with an 80px strip underneath. */
#define SCREEN_W 1280
#define SCREEN_H 720
#define COLS 32
#define ROWS 16
#define TILE 40
#define MAX_GUARDS 6
#define MAX_PLAYERS 2

#define START_LIVES 5
#define PLAYER_SPEED 4.8f       /* tiles a second */
#define FALL_START 3.0f         /* a fall starts gently and gathers speed */
#define FALL_ACCEL 22.0f
#define FALL_SPEED 9.0f
#define HOLE_TIME 9.0f          /* seconds a dug hole stays open */
#define TRAP_TIME 4.4f          /* seconds before a stoat climbs out of one */
#define DIG_TIME 0.3f
#define DRILL_TIME 0.8f         /* rock takes longer than earth */
#define BUILD_TIME 0.4f
#define DRILL_HOLES 3           /* a drill is worn out after this many holes */
#define WOOD_PIECES 3           /* a bundle of wood makes this many pieces of ladder */

enum {
    T_EMPTY,
    T_EARTH,                    /* solid, can be dug */
    T_ROCK,                     /* solid, cannot */
    T_ROOT,                     /* ladder */
    T_VINE,                     /* bar to hang from */
    T_HIDDEN,                   /* the way out: a ladder once every turnip is collected */
};

/* things lying about to pick up, and what a digger is busy doing with the tool in his hands */
enum { ITEM_NONE, ITEM_DRILL, ITEM_WOOD };
enum { ACT_DIG, ACT_DRILL, ACT_BUILD };

enum { ST_READY, ST_PLAY, ST_DEAD, ST_CLEAR, ST_OVER };

/* why the last life was lost */
enum { WHY_NONE, WHY_BURIED, WHY_CAUGHT, WHY_GAVE_UP };

enum {
    SFX_GOLD = 1, SFX_DIG = 2, SFX_TRAP = 4, SFX_DIE = 8, SFX_CLEAR = 16,
    SFX_REVEAL = 32, SFX_CRUSH = 64, SFX_LAND = 128, SFX_OVER = 256,
    SFX_DRILL = 512, SFX_BUILD = 1024, SFX_PICK = 2048,
};

typedef struct {
    int dx, dy;                 /* held: -1, 0 or 1 each way (dy 1 is down) */
    bool digL, digR;            /* pressed this frame: dig, or drill where it is rock and he has a drill */
    bool use;                   /* pressed this frame: build a piece of ladder from the wood he carries */
    bool giveUp;                /* pressed this frame: lose a life and start the level again */
} Input;

/* Everyone stands on a tile and moves one tile at a time: (x, y) is the tile they are leaving,
   (dx, dy) the way they are going and t how far along, 0 to 1. */
typedef struct {
    int x, y, dx, dy;
    float t;
    int face;                   /* -1 left, 1 right */
    bool falling;
    float fallV;                /* how fast the fall is going */
    float anim;                 /* tiles travelled, for the stride */
    float run;                  /* 0 standing, 1 in full stride: eased, so the run starts and stops smoothly */
} Body;

typedef struct {
    Body b;
    float digBusy;              /* > 0 while the spade, drill or hammer is out */
    int digDir, digWant;
    float digWantTime;
    int act;                    /* ACT_: which of them it is */
    int drills, wood;           /* holes left in the drill he carries, and pieces of ladder left in his wood */
    float useWantTime;          /* > 0: he has asked to build, and will once square on a tile */
} Digger;

typedef struct {
    Body b;
    bool trapped;               /* stuck in a dug hole */
    float trapTime;
    bool hasGold;
    float carry;                /* seconds until it puts the turnip down again */
    float respawn;              /* > 0 while it is still appearing at the top */
    float stuck;
} Guard;

typedef struct {
    unsigned char tile[ROWS][COLS];
    float hole[ROWS][COLS];     /* > 0: this earth or rock is dug out and closes when it reaches 0 */
    unsigned char item[ROWS][COLS];     /* ITEM_: what lies here to be picked up */
    bool built[ROWS][COLS];     /* a piece of ladder a digger has put up here */
    bool gold[ROWS][COLS];
    Digger players[MAX_PLAYERS];
    int numPlayers;             /* one digger, or two working together: they share the lives and the score */
    Guard guards[MAX_GUARDS];
    int numGuards;
    int level, lap;             /* lap counts trips through the whole set; stoats get quicker */
    int lives, score;
    int goldLeft;               /* on the ground or carried by a stoat */
    bool revealed;
    int state;
    float stateTime, time;
    unsigned rng;
    int sfx;                    /* SFX_ bits raised this frame */
    int why;                    /* WHY_: how the last life was lost */
    int deadWho;                /* which diggers it happened to, a bit each */
} Game;

typedef struct {
    const char *name;
    const char *rows[ROWS];
} Level;
extern const Level LEVELS[];
extern const int NUM_LEVELS;

/* game.c */
void game_new(Game *g, int level, int players);
void game_load(Game *g, const char *const rows[ROWS]);          /* lays a level out; score and lives stay */
void game_update(Game *g, const Input in[MAX_PLAYERS], float dt);
void game_drop_player(Game *g);                                 /* the second digger has gone: carry on with one */
int game_tile(const Game *g, int x, int y, bool plan);          /* what the tile acts as right now */
bool game_supported(const Game *g, int x, int y, bool plan, const Guard *self);
int game_moves(const Game *g, int x, int y, bool plan, int out[4][2]);
float game_guard_speed(const Game *g);

/* render.c */
void render_world(const Game *g, bool banners, int me);         /* me: the digger played here in a network game, else -1 */
void render_hud(const Game *g, int best, const char *keys);
void render_menu(int best, int startLevel, const char *notice);
void render_host(const char *ip, bool failed);
void render_join(char ips[][16], int count, int sel, const char *typed, const char *status);
void render_overlay(const char *title, const char *sub);
void render_icon(const char *path);
void render_poses(void);

/* sound.c */
void sound_init(void);
void sound_close(void);
void sound_frame(const Game *g);
void sound_toggle(void);
bool sound_on(void);

/* net.c: two machines on one network */
typedef struct Net Net;
Net  *net_host(void);                                   /* open a game for someone to join; NULL if the port is taken */
Net  *net_guest(void);                                  /* start listening for hosts */
int   net_found(Net *n, char ips[][16], int max);
bool  net_join(Net *n, const char *ip);
void  net_poll(Net *n);
bool  net_ready(const Net *n);                          /* connected and talking */
bool  net_failed(const Net *n);
bool  net_joining(const Net *n);
bool  net_dropped(const Net *n);                        /* was connected, now is not */
void  net_send_input(Net *n, const Input *in, float dt);        /* guest, once a frame */
void  net_recv_input(Net *n, Input *in, float dt);              /* host, once a frame */
int   net_send_state(Net *n, const Game *g, const Input *mine); /* host; the bytes sent, 0 if it was skipped */
bool  net_recv_state(Net *n, Game *g);
void  net_predict(Net *n, Game *g, bool fresh);                 /* guest: play on from the host's last word */
void  net_close(Net *n);
const char *net_local_ip(void);

/* selftest.c */
int selftest(void);

#endif
