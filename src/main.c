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

enum { SCR_MENU, SCR_PLAY };
static int screen = SCR_MENU;
static bool paused;
static int startLevel;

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
static void NoteScore(void) {
    if (game.score <= best) return;
    best = game.score;
    FILE *f = fopen(BestPath(), "w");
    if (!f) return;
    fprintf(f, "%d\n", best);
    fclose(f);
}

/* ---------- controls ----------
   Keyboard: arrows or WASD to move, Z/Q and X/E to dig left and right, R to restart the level.
   Gamepad: D-pad or left stick, shoulder buttons or X/B to dig, Back to restart the level. */
#define PAD 0
static bool PadDown(int button) { return IsGamepadAvailable(PAD) && IsGamepadButtonDown(PAD, button); }
static bool PadPressed(int button) { return IsGamepadAvailable(PAD) && IsGamepadButtonPressed(PAD, button); }
static float PadAxis(int axis) { return IsGamepadAvailable(PAD) ? GetGamepadAxisMovement(PAD, axis) : 0; }

static Input ReadInput(void) {
    Input in = { 0 };
    bool left = IsKeyDown(KEY_LEFT) || IsKeyDown(KEY_A) || PadDown(GAMEPAD_BUTTON_LEFT_FACE_LEFT) || PadAxis(GAMEPAD_AXIS_LEFT_X) < -0.5f;
    bool right = IsKeyDown(KEY_RIGHT) || IsKeyDown(KEY_D) || PadDown(GAMEPAD_BUTTON_LEFT_FACE_RIGHT) || PadAxis(GAMEPAD_AXIS_LEFT_X) > 0.5f;
    bool up = IsKeyDown(KEY_UP) || IsKeyDown(KEY_W) || PadDown(GAMEPAD_BUTTON_LEFT_FACE_UP) || PadAxis(GAMEPAD_AXIS_LEFT_Y) < -0.5f;
    bool down = IsKeyDown(KEY_DOWN) || IsKeyDown(KEY_S) || PadDown(GAMEPAD_BUTTON_LEFT_FACE_DOWN) || PadAxis(GAMEPAD_AXIS_LEFT_Y) > 0.5f;
    in.dx = (right ? 1 : 0) - (left ? 1 : 0);
    in.dy = (down ? 1 : 0) - (up ? 1 : 0);
    in.digL = IsKeyPressed(KEY_Z) || IsKeyPressed(KEY_Q) || PadPressed(GAMEPAD_BUTTON_LEFT_TRIGGER_1) || PadPressed(GAMEPAD_BUTTON_RIGHT_FACE_LEFT);
    in.digR = IsKeyPressed(KEY_X) || IsKeyPressed(KEY_E) || PadPressed(GAMEPAD_BUTTON_RIGHT_TRIGGER_1) || PadPressed(GAMEPAD_BUTTON_RIGHT_FACE_RIGHT);
    in.giveUp = IsKeyPressed(KEY_R) || PadPressed(GAMEPAD_BUTTON_MIDDLE_LEFT);
    return in;
}
static bool StartPressed(void) {
    return IsKeyPressed(KEY_ENTER) || IsKeyPressed(KEY_SPACE) || PadPressed(GAMEPAD_BUTTON_RIGHT_FACE_DOWN);
}

static void ToMenu(void) {
    NoteScore();
    game_new(&game, startLevel);
    screen = SCR_MENU;
    paused = false;
}

int main(int argc, char **argv) {
    if (argc > 1 && strcmp(argv[1], "--selftest") == 0) return selftest();
    /* --shot name.png [level] [frames] saves a picture and quits; no frames pictures the menu */
    const char *shot = NULL;
    int shotFrames = 0;
    bool poses = false;                 /* --poses name.png pictures the digger in every pose */
    for (int i = 1; i < argc; i++)
        if (strcmp(argv[i], "--poses") == 0 && i + 1 < argc) { shot = argv[++i]; poses = true; }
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
    game_new(&game, startLevel);
    if (shot && shotFrames) screen = SCR_PLAY;
    int frame = 0;
    bool quit = false;
    while (!WindowShouldClose() && !quit) {
        float dt = GetFrameTime();
        if (dt > 0.05f) dt = 0.05f;

        if (IsKeyPressed(KEY_M)) sound_toggle();
        if (IsKeyPressed(KEY_F) && !shot) ToggleBorderlessWindowed();

        if (screen == SCR_MENU) {
            game.time += dt;
            int step = (IsKeyPressed(KEY_RIGHT) || IsKeyPressed(KEY_D) || PadPressed(GAMEPAD_BUTTON_LEFT_FACE_RIGHT) ? 1 : 0) -
                       (IsKeyPressed(KEY_LEFT) || IsKeyPressed(KEY_A) || PadPressed(GAMEPAD_BUTTON_LEFT_FACE_LEFT) ? 1 : 0);
            if (step) {
                startLevel = (startLevel + step + NUM_LEVELS) % NUM_LEVELS;
                game_new(&game, startLevel);
            }
            if (StartPressed()) { game_new(&game, startLevel); screen = SCR_PLAY; }
            else if (IsKeyPressed(KEY_ESCAPE)) quit = true;
        } else {
            bool over = game.state == ST_OVER;
            if ((IsKeyPressed(KEY_P) || PadPressed(GAMEPAD_BUTTON_MIDDLE_RIGHT)) && !over) paused = !paused;
            if (IsKeyPressed(KEY_ESCAPE)) ToMenu();
            else if (over) {
                NoteScore();
                if (StartPressed()) game_new(&game, startLevel);
            } else if (!paused) {
                Input in = ReadInput();
                if (shot) { dt = 1 / 60.0f; in = (Input){ 0 }; in.dx = frame < 40 ? 1 : 0; in.digL = frame == 40; }
                game_update(&game, &in, dt);
            }
        }
        sound_frame(&game);
        game.sfx = 0;

        Camera2D cam = FitCamera();
        BeginDrawing();
        ClearBackground(BLACK);
        BeginMode2D(cam);
        render_world(&game, screen == SCR_PLAY);
        render_hud(&game, best);
        if (screen == SCR_MENU) render_menu(best, startLevel);
        else if (game.state == ST_OVER) render_overlay("GAME OVER", TextFormat("score %d    Enter to dig again, Esc for the menu", game.score));
        else if (paused) render_overlay("PAUSED", "P to carry on, Esc for the menu");
        if (!sound_on()) DrawText("SOUND OFF", SCREEN_W - 96, 14, 10, RAYWHITE);
        if (poses) render_poses();
        EndMode2D();
        DrawBars(cam);
        EndDrawing();
        if (shot && ++frame >= (shotFrames ? shotFrames : 5)) { TakeScreenshot(shot); break; }
    }
    if (!shot) NoteScore();
    sound_close();
    CloseWindow();
    return 0;
}
