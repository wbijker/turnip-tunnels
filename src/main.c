#include "game.h"
#include "rlgl.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The picture is drawn in 1280x720 units and scaled to fit the window, with bars on the spare sides. */
static Camera2D FitCamera(void) {
    float sx = GetScreenWidth() / (float)SCREEN_W, sy = GetScreenHeight() / (float)SCREEN_H;
    float s = sx < sy ? sx : sy;
    Camera2D cam = { 0 };
    cam.zoom = s;
    cam.offset = (Vector2){ (GetScreenWidth() - SCREEN_W * s) * 0.5f, (GetScreenHeight() - SCREEN_H * s) * 0.5f };
    return cam;
}

static void DrawBars(Camera2D cam) {
    int w = GetScreenWidth(), h = GetScreenHeight();
    int ox = (int)cam.offset.x, oy = (int)cam.offset.y;
    if (ox > 0) { DrawRectangle(0, 0, ox, h, BLACK); DrawRectangle(w - ox - 1, 0, ox + 1, h, BLACK); }
    if (oy > 0) { DrawRectangle(0, 0, w, oy, BLACK); DrawRectangle(0, h - oy - 1, w, oy + 1, BLACK); }
}

static Game game;

enum { SCR_MENU, SCR_HOST, SCR_JOIN, SCR_PLAY };
static int screen = SCR_MENU;
static bool paused;
static int startLevel;

/* A game is played alone, by two at one keyboard, or by two over the network: there the host
   runs it and plays the first digger, and the guest sends its controls across and is shown what
   the host says happened. */
enum { SOLO, PAIR, HOST, GUEST };
static int role = SOLO;
static Net *net;
static Input remote;                    /* the guest's controls, as last heard by the host */
static const char *notice = "";         /* why the last network game ended, shown on the menu */
static char typed[16];                  /* an address typed on the join screen */
static int joinSel;

/* The best score, kept in a small file: on a Mac in the user's Application Support folder (an
   app bundle must not be written into), elsewhere beside the program. */
static int best;
static const char *BestPath(void) {
#ifdef __APPLE__
    const char *home = getenv("HOME");
    if (home) {
        const char *dir = TextFormat("%s/Library/Application Support/Turnip Tunnels", home);
        if (DirectoryExists(dir) || MakeDirectory(dir) == 0) return TextFormat("%s/highscore.dat", dir);
    }
#endif
    return TextFormat("%shighscore.dat", GetApplicationDirectory());
}
static void LoadBest(void) {
    FILE *f = fopen(BestPath(), "r");
    if (!f) return;
    if (fscanf(f, "%d", &best) != 1) best = 0;
    fclose(f);
}
static void NoteScore(void) {            /* only games played alone count */
    if (game.numPlayers != 1 || role != SOLO || game.score <= best) return;
    best = game.score;
    FILE *f = fopen(BestPath(), "w");
    if (!f) return;
    fprintf(f, "%d\n", best);
    fclose(f);
}

/* ---------- controls ----------
   Alone, or on one end of a network game, every key and the gamepad work the one digger: arrows
   or WASD to move, Z/Q and X/E to dig left and right, Space to build, R to restart the level;
   D-pad or left stick, shoulder buttons or X/B to dig, Y to build, Back to restart.
   Two at one keyboard split it: the first digger has WASD with Q and E, and C or left Shift to
   build; the second the arrows with comma and full stop, and slash or right Shift to build. One gamepad goes to the second digger, so one can sit back; with two,
   the first pad is the first digger's. */
enum { KEYS_ALL, KEYS_LEFT, KEYS_RIGHT };
static bool PadDown(int pad, int button) { return pad >= 0 && IsGamepadAvailable(pad) && IsGamepadButtonDown(pad, button); }
static bool PadPressed(int pad, int button) { return pad >= 0 && IsGamepadAvailable(pad) && IsGamepadButtonPressed(pad, button); }
static float PadAxis(int pad, int axis) { return pad >= 0 && IsGamepadAvailable(pad) ? GetGamepadAxisMovement(pad, axis) : 0; }

static Input ReadInput(int keys, int pad) {
    Input in = { 0 };
    bool l = keys != KEYS_RIGHT, r = keys != KEYS_LEFT, all = keys == KEYS_ALL;     /* which side of the keyboard counts */
    bool left = (r && IsKeyDown(KEY_LEFT)) || (l && IsKeyDown(KEY_A)) || PadDown(pad, GAMEPAD_BUTTON_LEFT_FACE_LEFT) || PadAxis(pad, GAMEPAD_AXIS_LEFT_X) < -0.5f;
    bool right = (r && IsKeyDown(KEY_RIGHT)) || (l && IsKeyDown(KEY_D)) || PadDown(pad, GAMEPAD_BUTTON_LEFT_FACE_RIGHT) || PadAxis(pad, GAMEPAD_AXIS_LEFT_X) > 0.5f;
    bool up = (r && IsKeyDown(KEY_UP)) || (l && IsKeyDown(KEY_W)) || PadDown(pad, GAMEPAD_BUTTON_LEFT_FACE_UP) || PadAxis(pad, GAMEPAD_AXIS_LEFT_Y) < -0.5f;
    bool down = (r && IsKeyDown(KEY_DOWN)) || (l && IsKeyDown(KEY_S)) || PadDown(pad, GAMEPAD_BUTTON_LEFT_FACE_DOWN) || PadAxis(pad, GAMEPAD_AXIS_LEFT_Y) > 0.5f;
    in.dx = (right ? 1 : 0) - (left ? 1 : 0);
    in.dy = (down ? 1 : 0) - (up ? 1 : 0);
    in.digL = (all && IsKeyPressed(KEY_Z)) || (l && IsKeyPressed(KEY_Q)) || (r && IsKeyPressed(KEY_COMMA)) ||
              PadPressed(pad, GAMEPAD_BUTTON_LEFT_TRIGGER_1) || PadPressed(pad, GAMEPAD_BUTTON_RIGHT_FACE_LEFT);
    in.digR = (all && IsKeyPressed(KEY_X)) || (l && IsKeyPressed(KEY_E)) || (r && IsKeyPressed(KEY_PERIOD)) ||
              PadPressed(pad, GAMEPAD_BUTTON_RIGHT_TRIGGER_1) || PadPressed(pad, GAMEPAD_BUTTON_RIGHT_FACE_RIGHT);
    in.use = (all && IsKeyPressed(KEY_SPACE)) || (l && (IsKeyPressed(KEY_C) || IsKeyPressed(KEY_LEFT_SHIFT))) ||
             (r && (IsKeyPressed(KEY_SLASH) || IsKeyPressed(KEY_RIGHT_SHIFT))) || PadPressed(pad, GAMEPAD_BUTTON_RIGHT_FACE_UP);
    in.giveUp = IsKeyPressed(KEY_R) || PadPressed(pad, GAMEPAD_BUTTON_MIDDLE_LEFT);
    return in;
}
static bool StartPressed(void) {
    return IsKeyPressed(KEY_ENTER) || IsKeyPressed(KEY_SPACE) || PadPressed(0, GAMEPAD_BUTTON_RIGHT_FACE_DOWN);
}

static void Hangup(void) {
    net_close(net);
    net = NULL;
}

static void ToMenu(const char *why) {
    NoteScore();
    Hangup();
    role = SOLO;
    game_new(&game, startLevel, 1);
    screen = SCR_MENU;
    paused = false;
    notice = why;
}

/* --shot plays a little so the picture has something in it: both diggers walk apart and dig */
static Input DemoInput(int frame, int who) {
    Input in = { 0 };
    in.dx = frame < 40 ? (who ? -1 : 1) : 0;
    in.digL = frame == 40;
    return in;
}

int main(int argc, char **argv) {
    if (argc > 1 && strcmp(argv[1], "--selftest") == 0) return selftest();
    /* --shot name.png [level] [frames] saves a picture and quits; no frames pictures the menu.
       --two starts a game for two at this keyboard; --host and --join <address> go straight to a
       network game without the menu */
    const char *shot = NULL, *joinTo = NULL;
    bool hostNow = false, twoNow = false;
    int shotFrames = 0;
    bool poses = false;                 /* --poses name.png pictures the digger in every pose */
    for (int i = 1; i < argc; i++)
        if (strcmp(argv[i], "--poses") == 0 && i + 1 < argc) { shot = argv[++i]; poses = true; }
        else if (strcmp(argv[i], "--two") == 0) twoNow = true;
        else if (strcmp(argv[i], "--host") == 0) hostNow = true;
        else if (strcmp(argv[i], "--join") == 0 && i + 1 < argc) joinTo = argv[++i];
        else if (strcmp(argv[i], "--shot") == 0 && i + 1 < argc) {
            shot = argv[++i];
            if (i + 1 < argc && atoi(argv[i + 1]) > 0) startLevel = (atoi(argv[++i]) - 1) % NUM_LEVELS;
            if (i + 1 < argc && atoi(argv[i + 1]) > 0) shotFrames = atoi(argv[++i]);
        }
    bool iconMode = argc > 2 && strcmp(argv[1], "--icon") == 0;    /* draw the app icon and quit */
    SetConfigFlags(FLAG_MSAA_4X_HINT | FLAG_WINDOW_RESIZABLE | FLAG_VSYNC_HINT | (iconMode ? FLAG_WINDOW_HIDDEN : 0));
    InitWindow(SCREEN_W, SCREEN_H, "Turnip Tunnels");
    SetExitKey(KEY_NULL);
    SetTargetFPS(60);
    rlDisableBackfaceCulling();         /* shapes get mirrored when someone faces left */

    if (iconMode) { render_icon(argv[2]); CloseWindow(); return 0; }
    if (!shot) ToggleBorderlessWindowed();      /* start full screen; F switches; pictures keep the 1280x720 window */
    if (!shot) sound_init();
    LoadBest();
    game_new(&game, startLevel, twoNow ? 2 : 1);
    if (hostNow) { net = net_host(); screen = SCR_HOST; }
    else if (joinTo) {
        net = net_guest();
        screen = SCR_JOIN;
        snprintf(typed, sizeof typed, "%s", joinTo);
        if (net) net_join(net, typed);
    } else if (twoNow) { role = PAIR; screen = SCR_PLAY; }
    else if (shot && shotFrames) screen = SCR_PLAY;
    int frame = 0;
    bool quit = false;
    while (!WindowShouldClose() && !quit) {
        float dt = GetFrameTime();
        if (dt > 0.05f) dt = 0.05f;

        if (IsKeyPressed(KEY_M)) sound_toggle();
        if (IsKeyPressed(KEY_F) && !shot) ToggleBorderlessWindowed();
        char found[4][16];
        int numFound = 0;
        const char *status = "";
        if (net) net_poll(net);

        if (screen != SCR_PLAY) game.time += dt;
        if (screen == SCR_MENU) {
            int step = (IsKeyPressed(KEY_RIGHT) || IsKeyPressed(KEY_D) || PadPressed(0, GAMEPAD_BUTTON_LEFT_FACE_RIGHT) ? 1 : 0) -
                       (IsKeyPressed(KEY_LEFT) || IsKeyPressed(KEY_A) || PadPressed(0, GAMEPAD_BUTTON_LEFT_FACE_LEFT) ? 1 : 0);
            if (step) {
                startLevel = (startLevel + step + NUM_LEVELS) % NUM_LEVELS;
                game_new(&game, startLevel, 1);
            }
            if (StartPressed() || IsKeyPressed(KEY_ONE)) { role = SOLO; game_new(&game, startLevel, 1); screen = SCR_PLAY; notice = ""; }
            else if (IsKeyPressed(KEY_TWO)) { role = PAIR; game_new(&game, startLevel, 2); screen = SCR_PLAY; notice = ""; }
            else if (IsKeyPressed(KEY_THREE)) { net = net_host(); screen = SCR_HOST; notice = ""; }
            else if (IsKeyPressed(KEY_FOUR)) { net = net_guest(); screen = SCR_JOIN; notice = ""; typed[0] = 0; joinSel = 0; }
            else if (IsKeyPressed(KEY_ESCAPE)) quit = true;
        } else if (screen == SCR_HOST) {
            if (IsKeyPressed(KEY_ESCAPE)) ToMenu("");
            else if (net && net_ready(net)) {                   /* someone has joined: off we go */
                role = HOST;
                remote = (Input){ 0 };
                game_new(&game, startLevel, 2);
                screen = SCR_PLAY;
            }
        } else if (screen == SCR_JOIN) {
            numFound = net ? net_found(net, found, 4) : 0;
            if (joinSel >= numFound) joinSel = numFound ? numFound - 1 : 0;
            if (IsKeyPressed(KEY_DOWN) && joinSel < numFound - 1) joinSel++;
            if (IsKeyPressed(KEY_UP) && joinSel > 0) joinSel--;
            for (int c; (c = GetCharPressed()) != 0;)           /* an address is digits and dots */
                if (((c >= '0' && c <= '9') || c == '.') && strlen(typed) < 15) { int n = (int)strlen(typed); typed[n] = (char)c; typed[n + 1] = 0; }
            if (IsKeyPressed(KEY_BACKSPACE) && typed[0]) typed[strlen(typed) - 1] = 0;
            if (IsKeyPressed(KEY_ESCAPE)) ToMenu("");
            else if (net && net_ready(net)) {
                role = GUEST;
                game_new(&game, startLevel, 2);                 /* the host's first word says which level it really is */
                screen = SCR_PLAY;
            } else if (net && IsKeyPressed(KEY_ENTER) && !net_joining(net)) {
                const char *ip = typed[0] ? typed : numFound ? found[joinSel] : NULL;
                if (ip) net_join(net, ip);
            }
            if (net) status = net_joining(net) ? "connecting..." : net_failed(net) ? "no answer" : "";
        } else if (role == GUEST) {
            /* the host runs the game: send the controls over, take what comes back, and play on from
               there through the frames the host has yet to hear about */
            Input in = shot ? DemoInput(frame, 1) : ReadInput(KEYS_ALL, 0);
            net_send_input(net, &in, dt);
            net_predict(net, &game, net_recv_state(net, &game));
            if (net_dropped(net)) ToMenu("The host has left the game.");
            else if (IsKeyPressed(KEY_ESCAPE)) ToMenu("");
        } else {
            if (net && net_dropped(net)) {                      /* the guest has gone: carry on alone */
                Hangup();
                game_drop_player(&game);
                notice = "";
            }
            bool over = game.state == ST_OVER;
            Input mine = { 0 };
            if ((IsKeyPressed(KEY_P) || PadPressed(0, GAMEPAD_BUTTON_MIDDLE_RIGHT)) && !over && !net) paused = !paused;
            if (IsKeyPressed(KEY_ESCAPE)) ToMenu("");
            else if (over) {
                NoteScore();
                if (StartPressed()) game_new(&game, startLevel, game.numPlayers);
            } else if (!paused) {
                Input ins[MAX_PLAYERS] = { { 0 }, { 0 } };
                if (role == PAIR && game.numPlayers > 1) {
                    bool twoPads = IsGamepadAvailable(1);
                    ins[0] = ReadInput(KEYS_LEFT, twoPads ? 0 : -1);
                    ins[1] = ReadInput(KEYS_RIGHT, twoPads ? 1 : 0);
                } else ins[0] = ReadInput(KEYS_ALL, 0);
                if (shot) { dt = 1 / 60.0f; ins[0] = DemoInput(frame, 0); ins[1] = DemoInput(frame, 1); }
                if (net) { net_recv_input(net, &remote, dt); ins[1] = remote; }
                game_update(&game, ins, dt);
                mine = ins[0];
            }
            if (net) net_send_state(net, &game, &mine);         /* every frame, so the guest sees a game over too */
        }
        sound_frame(&game);
        game.sfx = 0;

        const char *keys = "Arrows / WASD move     Z X dig or drill     Space build ladder     R restart level (costs a life)     P pause     M sound     F full screen     Esc menu";
        if (role == PAIR) keys = "1: WASD move, Q E dig or drill, C build     2: arrows move, comma and full stop dig or drill, slash build     R restart level     P pause     Esc menu";
        if (role == HOST || role == GUEST) keys = "Arrows / WASD move     Z X dig or drill     Space build ladder     R restart level (costs a life)     M sound     F full screen     Esc leave the game";
        Camera2D cam = FitCamera();
        BeginDrawing();
        ClearBackground(BLACK);
        BeginMode2D(cam);
        render_world(&game, screen == SCR_PLAY, role == HOST && net ? 0 : role == GUEST ? 1 : -1);
        render_hud(&game, best, keys);
        if (screen == SCR_MENU) render_menu(best, startLevel, notice);
        else if (screen == SCR_HOST) render_host(net_local_ip(), net == NULL);
        else if (screen == SCR_JOIN) render_join(found, numFound, joinSel, typed, status);
        else if (game.state == ST_OVER)
            render_overlay("GAME OVER", role == GUEST ? TextFormat("score %d    waiting for the host to start again, Esc to leave", game.score)
                                                      : TextFormat("score %d    Enter to dig again, Esc for the menu", game.score));
        else if (paused) render_overlay("PAUSED", "P to carry on, Esc for the menu");
        if (!sound_on()) DrawText("SOUND OFF", SCREEN_W - 96, 14, 10, RAYWHITE);
        if (poses) render_poses();
        EndMode2D();
        DrawBars(cam);
        EndDrawing();
        if (shot && ++frame >= (shotFrames ? shotFrames : 5)) { TakeScreenshot(shot); break; }
    }
    if (!shot) NoteScore();
    net_close(net);
    sound_close();
    CloseWindow();
    return 0;
}
