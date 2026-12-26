// What the games share: input (the finger, taps, leaving), the best score, flecks, floating
// points, a screen shake and a few small pictures. The state is plain structs in each game's world.
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"

// ---- input and time, once per frame
typedef struct {
  int64_t now;      // us
  float dt;         // s since the last frame, at most 0.04
  bool down;        // a finger is on the strip
  bool press;       // it landed since the last frame
  bool tap;         // a short press ended
  float finger;     // its place, 0 left .. 1 right; -1 with no finger
  int64_t last, t_input;
  uint32_t presses, rest_presses;
} gin_t;

void gin_init(gin_t *g);
// `resting`: no run is on, so holding the middle (or a minute without a touch) leaves. Returns
// false to leave the game.
bool gin_step(gin_t *g, QueueHandle_t q, bool resting);
void gin_over(gin_t *g);       // a run ended: only a press that begins from now on restarts
bool gin_again(const gin_t *g, int64_t t_over);  // ... and it did (0.6 s after the end at least)

// ---- best score in the settings store
int game_best(const char *key, int *cache);
void game_save_best(const char *key, int *cache, int score);

// ---- effects
#define FX_BITS 48
#define FX_POPS 5
typedef struct {
  struct { float x, y, vx, vy, g; int64_t until; } bits[FX_BITS];
  struct { float x, y; int64_t until; char s[12]; } pops[FX_POPS];
  int64_t shake_until;
} fx_t;

void fx_burst(fx_t *fx, int64_t now, float x, float y, int n, float speed, float gravity);
void fx_puff(fx_t *fx, int64_t now, float x, float y, float vx, float vy, int ms);  // one fleck
void fx_pop(fx_t *fx, int64_t now, float x, float y, const char *s);  // text that floats up
void fx_shake(fx_t *fx, int64_t now, int ms);
void fx_step(fx_t *fx, int64_t now, float dt);
void fx_draw(const fx_t *fx, int64_t now);
void fx_shake_frame(const fx_t *fx, int64_t now, uint8_t *fb);  // last, on the finished frame

// ---- small pictures and helpers
float frand(float a, float b);
void game_sprite(const char *const *rows, int n, int x, int y);  // '#' lit, 'o' cleared
void game_dither(int x, int y, int w, int h, int phase);         // every other pixel
void game_coin(int cx, int cy, int64_t now);                     // a spinning 5 px coin
void game_capsule(int x, int y, char letter);                    // 11 x 11, x y = top left
void game_stars(int y, int h, int64_t now);                      // twinkling, in rows y..y+h
void game_skyline(float off, int ground, bool night);             // far roofs, lit windows at night
void game_card(int y, int h);                                    // a cleared band for text
