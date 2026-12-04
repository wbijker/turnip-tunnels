#include "game.h"
#include <math.h>

/* ---------- sound ----------
   Every sound is worked out from a formula when the game starts; there are no audio files. */

#define RATE 22050
enum { S_GOLD, S_DIG, S_TRAP, S_DIE, S_CLEAR, S_REVEAL, S_CRUSH, S_LAND, S_OVER, S_DRILL, S_BUILD, S_PICK, S_COUNT };
static Sound sounds[S_COUNT];
static bool ready, on = true;

static unsigned seed = 7;
static float Noise(void) {
    seed = seed * 1664525u + 1013904223u;
    return ((seed >> 8) & 0xFFFF) / 32767.5f - 1;
}
static float lowpass;                   /* running average, for thuds */
static float Rumble(float k) { lowpass += (Noise() - lowpass) * k; return lowpass; }
static float Tri(float phase) { phase -= floorf(phase); return 4 * fabsf(phase - 0.5f) - 1; }

/* a run of notes, each `len` seconds */
static float Tune(const float *notes, int count, float len, float t) {
    int n = (int)(t / len);
    if (n >= count) n = count - 1;
    float nt = t - n * len;
    return Tri(t * notes[n]) * 0.4f * expf(-nt * (n == count - 1 ? 4 : 9));
}

static float Sample(int which, float t, float secs) {
    static const float gold[2] = { 988, 1319 }, clear[5] = { 392, 494, 587, 784, 988 };
    static const float reveal[4] = { 523, 659, 784, 1047 }, over[4] = { 392, 330, 262, 196 }, pick[2] = { 659, 880 };
    switch (which) {
    case S_GOLD:   return Tune(gold, 2, 0.07f, t);
    case S_DIG:    return Rumble(0.35f) * 2.2f * (1 - t / secs) * (0.6f + 0.4f * sinf(2 * PI * 28 * t));
    case S_TRAP:   return sinf(2 * PI * (520 * t - 900 * t * t)) * 0.35f * (1 - t / secs);
    case S_DIE:    return (Tri(t * (440 - 520 * t)) * 0.4f + Noise() * 0.1f) * (1 - t / secs);
    case S_CLEAR:  return Tune(clear, 5, 0.13f, t);
    case S_REVEAL: return Tune(reveal, 4, 0.09f, t);
    case S_CRUSH:  return (Rumble(0.12f) * 3.0f + sinf(2 * PI * 80 * t) * 0.4f) * expf(-t * 9);
    case S_LAND:   return Rumble(0.2f) * 1.6f * expf(-t * 30);
    case S_OVER:   return Tune(over, 4, 0.22f, t);
    /* a motor whining up to speed with the bit chattering on the rock */
    case S_DRILL:  return (Tri(t * (70 + 60 * fminf(t * 6, 1))) * 0.3f + Noise() * 0.22f * (0.5f + 0.5f * Tri(t * 31))) * fminf(1, (secs - t) * 12);
    case S_BUILD: {                     /* two knocks of a hammer on wood */
        float k = t < 0.2f ? t : t - 0.2f;
        return (sinf(2 * PI * 620 * k) * 0.5f + Rumble(0.5f) * 1.2f) * expf(-k * 45);
    }
    default:       return Tune(pick, 2, 0.06f, t);
    }
}

static Sound Build(int which, float secs) {
    int n = (int)(secs * RATE);
    short *data = MemAlloc(n * sizeof(short));
    lowpass = 0;
    for (int i = 0; i < n; i++) {
        float v = Sample(which, i / (float)RATE, secs);
        if (i > n - 200) v *= (n - i) / 200.0f;             /* no click at the end */
        if (v > 1) v = 1;
        if (v < -1) v = -1;
        data[i] = (short)(v * 30000);
    }
    Wave w = { n, RATE, 16, 1, data };
    Sound s = LoadSoundFromWave(w);
    UnloadWave(w);
    return s;
}

void sound_init(void) {
    static const float secs[S_COUNT] = { 0.22f, 0.22f, 0.3f, 0.7f, 1.1f, 0.6f, 0.5f, 0.1f, 1.3f, 0.8f, 0.4f, 0.16f };
    InitAudioDevice();
    if (!IsAudioDeviceReady()) return;
    for (int i = 0; i < S_COUNT; i++) sounds[i] = Build(i, secs[i]);
    ready = true;
}

void sound_close(void) {
    if (!ready) return;
    for (int i = 0; i < S_COUNT; i++) UnloadSound(sounds[i]);
    CloseAudioDevice();
    ready = false;
}

void sound_toggle(void) { on = !on; }
bool sound_on(void) { return on; }

/* play whatever the rules raised this frame; the SFX_ bits are in the same order as the sounds */
void sound_frame(const Game *g) {
    if (!ready || !on) return;
    for (int i = 0; i < S_COUNT; i++)
        if (g->sfx & (1 << i)) PlaySound(sounds[i]);
}
