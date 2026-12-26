#include "gamefx.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "esp_random.h"
#include "esp_timer.h"
#include "fonts.h"
#include "freertos/task.h"
#include "games.h"
#include "gfx.h"
#include "settings.h"
#include "touch.h"

#define IDLE_US 60000000LL
#define POS_LEFT 0xE1   // raw strip position at the left end
#define POS_RIGHT 0x09  // and at the right end

void gin_init(gin_t *g) {
  memset(g, 0, sizeof *g);
  g->last = g->t_input = g->now = esp_timer_get_time();
  g->presses = touch_presses();
  g->finger = -1;
}

bool gin_step(gin_t *g, QueueHandle_t q, bool resting) {
  g->now = esp_timer_get_time();
  g->dt = (g->now - g->last) / 1e6f;
  if (g->dt > 0.04f) g->dt = 0.04f;
  g->last = g->now;
  g->down = touch_down();
  uint32_t p = touch_presses();
  g->press = p != g->presses;
  g->presses = p;
  g->finger = -1;
  if (g->down) {
    uint8_t pos, flags;
    touch_last(&pos, &flags);
    float u = (float)(POS_LEFT - (int)pos) / (float)(POS_LEFT - POS_RIGHT);
    g->finger = u < 0 ? 0 : u > 1 ? 1 : u;
    g->t_input = g->now;
  }
  g->tap = false;
  touch_event_t e;
  while (xQueueReceive(q, &e, 0)) {
    if (e.kind == TOUCH_TAP || e.kind == TOUCH_RELEASE) g->tap = true;
    if (e.kind == TOUCH_LONG && e.zone == 1 && resting) {
      while (touch_down()) vTaskDelay(pdMS_TO_TICKS(10));  // let go before the menu sees it
      xQueueReset(q);
      return false;
    }
  }
  return !((resting && g->now - g->t_input > IDLE_US) || ui_updating());
}

void gin_over(gin_t *g) { g->rest_presses = touch_presses(); }

bool gin_again(const gin_t *g, int64_t t_over) {
  return g->tap && g->now - t_over > 600000 && g->presses != g->rest_presses;
}

int game_best(const char *key, int *cache) {
  if (*cache < 0) {
    char b[12];
    *cache = settings_get_str(key, b, sizeof b) == ESP_OK ? atoi(b) : 0;
  }
  return *cache;
}

void game_save_best(const char *key, int *cache, int score) {
  char b[12];
  snprintf(b, sizeof b, "%d", score);
  settings_set_str(key, b);
  *cache = score;
}

float frand(float a, float b) { return a + (b - a) * (float)(esp_random() % 10000) / 10000.0f; }

void fx_puff(fx_t *fx, int64_t now, float x, float y, float vx, float vy, int ms) {
  for (int i = 0; i < FX_BITS; i++) {
    if (fx->bits[i].until > now) continue;
    fx->bits[i].x = x, fx->bits[i].y = y, fx->bits[i].vx = vx, fx->bits[i].vy = vy, fx->bits[i].g = 0;
    fx->bits[i].until = now + ms * 1000LL;
    return;
  }
}

void fx_burst(fx_t *fx, int64_t now, float x, float y, int n, float speed, float gravity) {
  for (int i = 0; i < FX_BITS && n > 0; i++) {
    if (fx->bits[i].until > now) continue;
    float a = frand(0, 6.283f), v = frand(speed * 0.4f, speed);
    fx->bits[i].x = x, fx->bits[i].y = y, fx->bits[i].vx = v * cosf(a), fx->bits[i].vy = v * sinf(a);
    fx->bits[i].g = gravity;
    fx->bits[i].until = now + 250000 + (int64_t)(esp_random() % 350000);
    n--;
  }
}

void fx_pop(fx_t *fx, int64_t now, float x, float y, const char *s) {
  int k = 0;  // a free one, else the oldest
  for (int i = 0; i < FX_POPS; i++) {
    if (fx->pops[i].until < fx->pops[k].until) k = i;
  }
  fx->pops[k].x = x, fx->pops[k].y = y < 22 ? 22 : y, fx->pops[k].until = now + 750000;
  strlcpy(fx->pops[k].s, s, sizeof fx->pops[k].s);
}

void fx_shake(fx_t *fx, int64_t now, int ms) { fx->shake_until = now + ms * 1000LL; }

void fx_step(fx_t *fx, int64_t now, float dt) {
  for (int i = 0; i < FX_BITS; i++) {
    if (fx->bits[i].until <= now) continue;
    fx->bits[i].x += fx->bits[i].vx * dt;
    fx->bits[i].y += fx->bits[i].vy * dt;
    fx->bits[i].vy += fx->bits[i].g * dt;
  }
  for (int i = 0; i < FX_POPS; i++) {
    if (fx->pops[i].until > now) fx->pops[i].y -= 18.0f * dt;
  }
}

void fx_draw(const fx_t *fx, int64_t now) {
  for (int i = 0; i < FX_BITS; i++) {
    if (fx->bits[i].until > now) gfx_pixel((int)fx->bits[i].x, (int)fx->bits[i].y, 15);
  }
  for (int i = 0; i < FX_POPS; i++) {
    if (fx->pops[i].until <= now) continue;
    int w = gfx_text_width(&font_small, fx->pops[i].s);
    int x = (int)fx->pops[i].x, y = (int)fx->pops[i].y;
    if (x < w / 2 + 2) x = w / 2 + 2;
    if (x > GFX_W - w / 2 - 2) x = GFX_W - w / 2 - 2;
    gfx_fill(x - w / 2 - 1, y + 3, w + 2, 9, 0);  // the capitals sit in rows 4..10 of the line
    gfx_text(&font_small, x, y, fx->pops[i].s, 15, GFX_CENTER);
  }
}

void fx_shake_frame(const fx_t *fx, int64_t now, uint8_t *fb) {
  if (fx->shake_until <= now) return;
  int dy = (now / 35000) & 1 ? 2 : -2;  // whole rows: the frame moves up or down
  if (dy > 0) {
    memmove(fb + dy * GFX_STRIDE, fb, (size_t)(GFX_H - dy) * GFX_STRIDE);
    memset(fb, 0, (size_t)dy * GFX_STRIDE);
  } else {
    memmove(fb, fb - dy * GFX_STRIDE, (size_t)(GFX_H + dy) * GFX_STRIDE);
    memset(fb + (GFX_H + dy) * GFX_STRIDE, 0, (size_t)(-dy) * GFX_STRIDE);
  }
}

void game_sprite(const char *const *rows, int n, int x, int y) {
  for (int r = 0; r < n; r++) {
    for (int c = 0; rows[r][c]; c++) {
      if (rows[r][c] == '#') gfx_pixel(x + c, y + r, 15);
      else if (rows[r][c] == 'o') gfx_pixel(x + c, y + r, 0);
    }
  }
}

void game_dither(int x, int y, int w, int h, int phase) {
  for (int j = 0; j < h; j++) {
    for (int i = (j + phase) & 1; i < w; i += 2) gfx_pixel(x + i, y + j, 15);
  }
}

void game_coin(int cx, int cy, int64_t now) {
  static const int8_t W[4] = {2, 1, 0, 1};  // half width as it turns
  int h = W[(now / 110000) & 3];
  gfx_fill(cx - h, cy - 2, 2 * h + 1, 5, 15);
  if (h == 2) {  // round corners and a dark centre, seen from the front
    gfx_pixel(cx - 2, cy - 2, 0), gfx_pixel(cx + 2, cy - 2, 0);
    gfx_pixel(cx - 2, cy + 2, 0), gfx_pixel(cx + 2, cy + 2, 0);
    gfx_fill(cx, cy - 1, 1, 3, 0);
  }
}

void game_capsule(int x, int y, char letter) {
  gfx_fill(x, y, 11, 11, 0);
  gfx_fill(x + 2, y, 7, 1, 15);
  gfx_fill(x + 2, y + 10, 7, 1, 15);
  gfx_fill(x, y + 2, 1, 7, 15);
  gfx_fill(x + 10, y + 2, 1, 7, 15);
  gfx_pixel(x + 1, y + 1, 15), gfx_pixel(x + 9, y + 1, 15);
  gfx_pixel(x + 1, y + 9, 15), gfx_pixel(x + 9, y + 9, 15);
  char s[2] = {letter, 0};
  gfx_text(&font_small, x + 5 - gfx_text_width(&font_small, s) / 2, y - 2, s, 15, GFX_LEFT);
}

void game_stars(int y, int h, int64_t now) {
  for (int i = 0; i < 16; i++) {
    uint32_t k = (uint32_t)(i + 1) * 2654435761u;
    int x = i * 10 + (int)((k >> 8) % 9), yy = y + (int)((k >> 15) % (uint32_t)h);
    if (((now / 400000) + i) % 9 == 0) continue;
    gfx_pixel(x, yy, 15);
    if (i % 5 == 2) gfx_pixel(x - 1, yy, 15), gfx_pixel(x + 1, yy, 15), gfx_pixel(x, yy - 1, 15), gfx_pixel(x, yy + 1, 15);
  }
}

void game_card(int y, int h) { gfx_fill(0, y, GFX_W, h, 0); }

// The skyline: roofs from a hash of each building's number, far away, so it moves slowly. Only
// outlined with dots, so what matters in front stays clear.
void game_skyline(float off, int ground, bool night) {
  int first = (int)(off / 22), x = first * 22 - (int)off;
  int prev = 0;
  for (int b = first; x < GFX_W; b++, x += 22) {
    uint32_t h = (uint32_t)b * 2654435761u;
    int hgt = 12 + (int)((h >> 20) % 26), top = ground - hgt;
    for (int i = 0; i < 22; i += 2) gfx_pixel(x + i, top, 15);
    int hi = hgt > prev ? hgt : prev, lo = hgt > prev ? prev : hgt;
    for (int j = lo; j < hi; j += 2) gfx_pixel(x, ground - j, 15);
    if ((h >> 12) % 3 == 0) gfx_fill(x + 11, top - 5, 1, 5, 15);  // a mast
    if (night) {  // a few lit windows
      for (int j = 0; j < 3; j++) {
        uint32_t k = h >> (3 * j + 4);
        int wy = top + 4 + (int)(k % 4) * 5;
        if (wy < ground - 4) gfx_fill(x + 4 + (int)((k >> 2) % 3) * 5, wy, 2, 2, 15);
      }
    }
    prev = hgt;
  }
}
