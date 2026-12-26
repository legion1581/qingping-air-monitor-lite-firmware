// Sky Hop (games.h): a little drone flies past towers with a gap in each; a finger landing
// anywhere gives it a lift, and left there it glides. A tower passed scores one, a coin one more, and flying through the
// middle of a gap pays extra, more for every one in a row. S is a shield that takes one hit. The
// gaps narrow, the towers come faster and later some gaps drift up and down; night falls and
// lifts. A medal waits at 20, 60 and 120 points. Consecutive gaps never move more than a lift can
// climb or a fall can drop in the time between them.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_random.h"
#include "fonts.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "gamefx.h"
#include "games.h"
#include "gfx.h"
#include "touch.h"

static const char *TAG = "sky";

#define TOP 13            // the sky starts under the score line
#define GROUND 122
#define DRONE_X 34
#define DRONE_W 11
#define DRONE_H 7
// Slow enough for the touch strip: a finger manages a tap every 400 ms or so on it, and one every
// 730 ms keeps the drone level.
#define GRAVITY 300.0f    // px/s2
#define LIFT_V -110.0f    // px/s straight after a lift: it rises ~20 px
#define FALL_MAX 125.0f   // px/s, the fastest fall
#define GLIDE_MAX 28.0f   // ... with the finger left on the strip
#define SPEED0 42.0f
#define SPEED_MAX 66.0f
#define TOWER_W 14
#define CAP_W 18
#define CAP_H 4
#define SPACING 80        // px between towers
#define GAP0 58           // the first gaps, narrowing to GAP_MIN
#define GAP_MIN 42
#define MAX_SHIFT 38      // most a gap moves from one tower to the next
#define DRIFT 6           // px a drifting gap moves either way
#define DRIFT_FROM 14     // towers before any drift
#define MAX_TOWERS 4
#define MIDDLE 5          // px from the gap's middle that still counts as perfect
#define SAFE_US 1300000
#define DAY 16            // towers to nightfall, and to morning

typedef struct {
  bool on, passed, drift;
  uint8_t look;
  float x, y0, phase;
  int gap_y, gap_h;  // the gap's top now, and its height
  char item;         // 0, 'c' a coin, 'S' a shield, in the middle of the gap
} tower_t;
typedef struct {
  fx_t fx;
  gin_t in;
  tower_t towers[MAX_TOWERS];
  float y, vy, speed, scroll, near_mid;
  int score, passed, last_gap, streak, to_shield;
  bool shield;
  int64_t t_lift, safe_until;
} world_t;
static world_t *W;

static int s_best = -1;
int game_sky_best(void) { return game_best("sky_best", &s_best); }

typedef enum { READY, PLAY, FALL, OVER } state_t;

// ---- drawing

static void draw_drone(int x, int y, int frame, bool lifting) {  // 11 x 7
  if (frame & 1) {
    gfx_hline(x, y, 4, 15);
    gfx_hline(x + 7, y, 4, 15);
  } else {
    gfx_hline(x + 1, y, 2, 15);
    gfx_hline(x + 8, y, 2, 15);
  }
  gfx_pixel(x + 2, y + 1, 15), gfx_pixel(x + 8, y + 1, 15);
  gfx_fill(x + 1, y + 2, 9, 3, 15);
  gfx_pixel(x + 7, y + 3, 0), gfx_pixel(x + 8, y + 3, 0);  // window, looking ahead
  gfx_pixel(x + 10, y + 3, 15);
  gfx_pixel(x + 2, y + 5, 15), gfx_pixel(x + 8, y + 5, 15);
  gfx_hline(x + 1, y + 6, lifting ? 3 : 9, 15);
  if (lifting) gfx_hline(x + 7, y + 6, 3, 15);
}

static void column(int x, int y0, int y1, uint8_t look) {
  int h = y1 - y0;
  if (h <= 0) return;
  gfx_fill(x, y0, TOWER_W, h, 0);
  gfx_fill(x, y0, 1, h, 15);
  gfx_fill(x + TOWER_W - 1, y0, 1, h, 15);
  for (int j = 0; j < h; j++) {
    int yy = y0 + j, k = (yy - TOP) % 12;
    if (look == 0) {  // windows
      if (k % 6 == 3 || k % 6 == 4) gfx_fill(x + 3, yy, 3, 1, 15), gfx_fill(x + 8, yy, 3, 1, 15);
    } else if (look == 1) {  // a girder
      gfx_pixel(x + 1 + k, yy, 15), gfx_pixel(x + 12 - k, yy, 15);
    } else {  // stone, shaded on one side
      if (yy & 1) gfx_pixel(x + 10, yy, 15), gfx_pixel(x + 12, yy, 15);
      else gfx_pixel(x + 11, yy, 15);
      if (k == 0) gfx_hline(x + 2, yy, 5, 15);
    }
  }
}

static void draw_tower(const tower_t *t, int64_t now) {
  int x = (int)lroundf(t->x), cx = x - (CAP_W - TOWER_W) / 2, bot = t->gap_y + t->gap_h;
  column(x, TOP, t->gap_y - CAP_H, t->look);
  column(x, bot + CAP_H, GROUND, t->look);
  gfx_fill(cx, t->gap_y - CAP_H, CAP_W, CAP_H, 15);
  gfx_fill(cx, bot, CAP_W, CAP_H, 15);
  if (t->drift) {  // a lift line on the caps tells the moving ones
    gfx_fill(cx + 3, t->gap_y - 3, CAP_W - 6, 1, 0);
    gfx_fill(cx + 3, bot + 2, CAP_W - 6, 1, 0);
  }
  int my = t->gap_y + t->gap_h / 2;
  if (t->item == 'c') game_coin(x + TOWER_W / 2, my, now);
  else if (t->item) game_capsule(x + TOWER_W / 2 - 5, my - 5, t->item);
}

static void draw_medal(int cx, int cy, int score) {
  int kind = score >= 120 ? 3 : score >= 60 ? 2 : score >= 20 ? 1 : 0;
  if (!kind) return;
  for (int i = 0; i < 7; i++) gfx_pixel(cx - 6 + i / 2, cy - 17 + i, 15), gfx_pixel(cx + 6 - i / 2, cy - 17 + i, 15);  // ribbon
  for (int y = -10; y <= 10; y++) {
    for (int x = -10; x <= 10; x++) {
      int d = x * x + y * y;
      bool rim = d <= 104 && d > 76, in = d <= 50;
      if (rim || (in && (kind == 3 || (kind == 2 && ((x + y) & 1))))) gfx_pixel(cx + x, cy + y, 15);
    }
  }
  const uint8_t ink = kind == 3 ? 0 : 15;
  if (kind == 2) gfx_fill(cx - 3, cy - 5, 7, 10, 0);
  for (int k = 0; k < 5; k++) gfx_fill(cx - (k < 2 ? k : 4 - k), cy - 4 + 2 * k, 2 * (k < 2 ? k : 4 - k) + 1, 2, ink);
}

static void draw(state_t st, bool new_best, int64_t now, int frame) {
  static const char *const CLOUD[] = {
      ".....###.........", "...##...##.###...", "..#.......#...#..", ".#.............##",
      "#................#", ".################.",
  };
  gfx_clear();
  bool night = (W->passed / DAY) & 1;
  if (st != OVER) {
    if (night) {
      game_stars(18, 56, now);
      for (int y = -6; y <= 6; y++) {  // the moon
        for (int x = -6; x <= 6; x++) {
          if (x * x + y * y <= 38 && (x - 3) * (x - 3) + (y + 1) * (y + 1) > 30) gfx_pixel(130 + x, 28 + y, 15);
        }
      }
    } else {
      for (int i = 0; i < 2; i++) {
        int x = (int)fmodf(400 + i * 95 - W->scroll * 0.3f + 1.8e6f, 190) - 20;
        game_sprite(CLOUD, 6, x, i ? 44 : 24);
      }
    }
    game_skyline(W->scroll * 0.2f, GROUND, night);
  }
  for (int x = 0; x < GFX_W; x += 2) gfx_pixel(x, TOP - 2, 15);
  for (int x = -((int)W->scroll % 8); x < GFX_W; x += 8) {
    gfx_hline(x, GROUND, 4, 15);
    gfx_pixel(x + 6, GROUND + 3, 15);
  }
  if (st != OVER) {
    for (int i = 0; i < MAX_TOWERS; i++) {
      if (W->towers[i].on) draw_tower(&W->towers[i], now);
    }
    int y = (int)lroundf(W->y);
    if (now >= W->safe_until || ((now / 90000) & 1)) {
      draw_drone(DRONE_X, y, st == FALL ? 0 : frame / 2, st == PLAY && now - W->t_lift < 150000);
    }
    if (W->shield) {
      for (int k = 0; k < 24; k++) {
        float a = k * 0.2618f + now / 900000.0f;
        if (k % 3 != 2) gfx_pixel(DRONE_X + 5 + (int)lroundf(10 * cosf(a)), y + 3 + (int)lroundf(9 * sinf(a)), 15);
      }
    }
    fx_draw(&W->fx, now);
  }
  char s[24];
  if (st != READY) {
    snprintf(s, sizeof s, "%d", W->score);
    gfx_text(&font_small, 2, 0, s, 15, GFX_LEFT);
    snprintf(s, sizeof s, "best %d", s_best);
    gfx_text(&font_small, GFX_W - 2, 0, s, 15, GFX_RIGHT);
  }
  if (st == READY) {
    game_card(TOP, 28);
    game_card(74, 48);
    gfx_text(&font_medium, GFX_W / 2, 20, "Sky Hop", 15, GFX_CENTER);
    gfx_text(&font_small, GFX_W / 2, 74, "tap to lift, hold to glide", 15, GFX_CENTER);
    gfx_text(&font_small, GFX_W / 2, 85, "the middle of a gap pays", 15, GFX_CENTER);
    snprintf(s, sizeof s, "best %d", s_best);
    gfx_text(&font_small, GFX_W / 2, 98, s, 15, GFX_CENTER);
  } else if (st == OVER) {
    bool medal = W->score >= 20;
    int cx = medal ? 104 : GFX_W / 2;
    if (medal) draw_medal(30, 50, W->score);
    gfx_text(&font_medium, cx, 22, new_best ? "New best!" : "Crashed", 15, GFX_CENTER);
    snprintf(s, sizeof s, "%d", W->score);
    gfx_text(&font_medium, cx, 46, s, 15, GFX_CENTER);
    int next = W->score < 20 ? 20 : W->score < 60 ? 60 : W->score < 120 ? 120 : 0;
    if (next) {
      snprintf(s, sizeof s, "next medal at %d", next);
      gfx_text(&font_small, GFX_W / 2, 72, s, 15, GFX_CENTER);
    }
    gfx_text(&font_small, GFX_W / 2, 88, "tap to fly again", 15, GFX_CENTER);
    gfx_text(&font_small, GFX_W / 2, 99, "hold the middle to leave", 15, GFX_CENTER);
  }
}

// ---- the game

static void begin(void) {
  memset(W->towers, 0, sizeof W->towers);
  W->y = 60, W->vy = LIFT_V, W->speed = SPEED0;
  W->score = W->passed = W->streak = 0;
  W->last_gap = 47;
  W->to_shield = 9;
  W->shield = false;
  W->safe_until = 0;
  W->t_lift = W->in.now;
}

static void lift(void) {
  W->vy = LIFT_V;
  W->t_lift = W->in.now;
  for (int i = 0; i < 4; i++) {
    fx_puff(&W->fx, W->in.now, DRONE_X + 2 + (i & 1) * 6, W->y + DRONE_H, frand(-50, -10), frand(30, 70), 240);
  }
}

static void add_tower(float x) {
  tower_t *t = NULL;
  for (int i = 0; i < MAX_TOWERS && !t; i++) if (!W->towers[i].on) t = &W->towers[i];
  if (!t) return;
  int gap_h = GAP0 - W->passed / 4;
  if (gap_h < GAP_MIN) gap_h = GAP_MIN;
  bool drift = W->passed >= DRIFT_FROM && esp_random() % 100 < 35;
  int room = 8 + (drift ? DRIFT : 0), shift = MAX_SHIFT - (W->passed >= DRIFT_FROM ? DRIFT : 0);
  int lo = TOP + room, hi = GROUND - room - gap_h;
  int a = W->last_gap - shift, b = W->last_gap + shift;
  if (a < lo) a = lo;
  if (b > hi) b = hi;
  int gy = a + (int)(esp_random() % (uint32_t)(b - a + 1));
  *t = (tower_t){.on = true, .drift = drift, .look = (uint8_t)((W->passed / 8 + esp_random() % 2) % 3), .x = x,
                 .y0 = gy, .phase = frand(0, 6.28f), .gap_y = gy, .gap_h = gap_h};
  if (!W->shield && --W->to_shield <= 0) t->item = 'S', W->to_shield = 16;
  else if (esp_random() % 100 < 45) t->item = 'c';
  W->last_gap = gy;
}

// One step of a flight; true when it ends.
static bool step(void) {
  fx_t *fx = &W->fx;
  int64_t now = W->in.now;
  float dt = W->in.dt;
  if (W->in.press) lift();
  W->speed = fminf(SPEED_MAX, SPEED0 + W->passed * 0.8f);
  float rightmost = -1000;
  for (int i = 0; i < MAX_TOWERS; i++) {
    tower_t *t = &W->towers[i];
    if (!t->on) continue;
    t->x -= W->speed * dt;
    if (t->drift) t->phase += 2.2f * dt, t->gap_y = (int)lroundf(t->y0 + DRIFT * sinf(t->phase));
    if (t->x < -CAP_W) t->on = false;
    else if (t->x > rightmost) rightmost = t->x;
  }
  if (rightmost < GFX_W - SPACING) add_tower(rightmost < 0 ? GFX_W + 10 : rightmost + SPACING);
  W->vy = fminf(FALL_MAX, W->vy + GRAVITY * dt);
  bool glide = touch_down() && now - W->t_lift > 250000;
  if (glide && W->vy > GLIDE_MAX) W->vy = GLIDE_MAX;
  W->y += W->vy * dt;
  if (W->y < TOP) W->y = TOP, W->vy = 0;
  bool floor = W->y + DRONE_H >= GROUND, hit = floor;
  for (int i = 0; i < MAX_TOWERS; i++) {
    tower_t *t = &W->towers[i];
    if (!t->on) continue;
    float l = t->x - (CAP_W - TOWER_W) / 2.0f, r = l + CAP_W;
    float off = fabsf(W->y + DRONE_H / 2.0f - (t->gap_y + t->gap_h / 2.0f));
    if (DRONE_X + DRONE_W - 1 > l && DRONE_X + 1 < r) {
      if (W->y + 1 < t->gap_y || W->y + DRONE_H - 1 > t->gap_y + t->gap_h) hit = true;
      if (off < W->near_mid) W->near_mid = off;
      if (t->item && off < 11 && fabsf(t->x + TOWER_W / 2.0f - (DRONE_X + DRONE_W / 2.0f)) < 9) {
        if (t->item == 'c') {
          W->score++;
        } else {
          W->shield = true;
          fx_pop(fx, now, DRONE_X + 8, W->y - 18, "shield");
        }
        fx_burst(fx, now, t->x + TOWER_W / 2.0f, t->gap_y + t->gap_h / 2.0f, 6, 60, 0);
        t->item = 0;
      }
    }
    if (!t->passed && r < DRONE_X) {
      t->passed = true;
      W->passed++;
      W->score++;
      if (W->near_mid <= MIDDLE && now >= W->safe_until) {
        if (W->streak < 3) W->streak++;
        W->score += W->streak;
        char s[16];
        snprintf(s, sizeof s, "+%d", W->streak);
        fx_pop(fx, now, DRONE_X + 8, W->y - 18, s);
      } else {
        W->streak = 0;
      }
      W->near_mid = 999;
    }
  }
  if (!hit) return false;
  if (now < W->safe_until) {
    if (floor) W->y = GROUND - DRONE_H, lift();
    return false;
  }
  fx_burst(fx, now, DRONE_X + 6, W->y + 3, 16, 90, 200);
  fx_shake(fx, now, 240);
  if (!W->shield) return true;
  W->shield = false;
  W->streak = 0;
  W->safe_until = now + SAFE_US;
  lift();
  return false;
}

void game_sky(QueueHandle_t q, uint8_t *fb, void (*show)(const uint8_t *fb)) {
  game_sky_best();
  W = heap_caps_calloc(1, sizeof *W, MALLOC_CAP_SPIRAM);
  if (!W) return;
  gin_init(&W->in);
  W->near_mid = 999;
  state_t st = READY;
  bool new_best = false;
  int64_t t_fall = 0, t_over = 0;
  int frame = 0;
  ESP_LOGI(TAG, "Sky Hop");
  while (gin_step(&W->in, q, st == READY || st == OVER)) {
    int64_t now = W->in.now;
    float dt = W->in.dt;
    frame++;
    if ((st == READY && W->in.tap) || (st == OVER && gin_again(&W->in, t_over))) {
      begin();
      W->near_mid = 999;
      new_best = false;
      st = PLAY;
    } else if (st == READY) {
      W->y = 56 + 4 * sinf(now / 300000.0f);  // hovering
    } else if (st == PLAY && step()) {
      st = FALL;
      t_fall = now;
      if (W->vy < 0) W->vy = 0;
    } else if (st == FALL) {
      W->vy += GRAVITY * dt;
      W->y += W->vy * dt;
      if (W->y + DRONE_H > GROUND) W->y = GROUND - DRONE_H, W->vy = 0;
      if (now - t_fall > 700000) {
        st = OVER;
        t_over = now;
        gin_over(&W->in);
        if (W->score > s_best) {
          game_save_best("sky_best", &s_best, W->score);
          new_best = true;
        }
        ESP_LOGI(TAG, "over at %d, %d towers (best %d)", W->score, W->passed, s_best);
      }
    }
    if (st == READY || st == PLAY) W->scroll += (st == PLAY ? W->speed : SPEED0 * 0.6f) * dt;
    fx_step(&W->fx, now, dt);
    gfx_bind(fb);
    draw(st, new_best, now, frame);
    fx_shake_frame(&W->fx, now, fb);
    show(fb);
    vTaskDelay(pdMS_TO_TICKS(12));
  }
  ESP_LOGI(TAG, "left, best %d", s_best);
  free(W);
  W = NULL;
}
