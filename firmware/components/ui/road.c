// Highway (games.h): a top-down road on the 1-bit panel. Your car glides to the lane under the
// finger (left end = left lane) while slower traffic comes down the four lanes. Coins mark the way
// through; leaving a lane at the last moment is a close call and pays; N is a nitro that smashes
// through traffic, S a shield that takes one crash. Later on some cars blink and change lanes. The
// country, a city, a desert and a bridge go by. It is always passable: one lane is kept open all
// the way down and only moves to a neighbouring lane, with a stretch where both are clear; nobody
// changes into it.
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

static const char *TAG = "road";

#define ROAD_L 20        // the road's inside, x 20..139: four lanes of 30 px
#define ROAD_R 140
#define LANES 4
#define LANE_W 30
#define CAR_W 12
#define CAR_H 20
#define TRUCK_W 14
#define TRUCK_H 34
#define PLAYER_Y 100     // the top of your car
#define SPEED0 70.0f     // px/s the road moves at the start
#define SPEED_MAX 230.0f
#define SPEED_UP 3.0f    // px/s gained every second
#define TRAFFIC 0.55f    // traffic comes down at this share of the road's speed
#define MAX_CARS 8
#define MAX_ITEMS 10
#define DASH 8
#define SHIFT_CLEAR 85.0f // traffic px both lanes stay clear while the open lane moves over
#define CLOSE_PX 24.0f    // leaving a lane with a car this near is a close call
#define NITRO_US 2600000
#define SAFE_US 1200000
#define TURN_FROM 250     // points from which cars change lanes
#define ROW 32            // px between things by the road
#define ZONE_ROWS 150     // rows of one landscape

typedef struct {
  bool on, truck;
  int lane, to;       // `to` differs from `lane` while it signals and changes over
  uint8_t safe;       // the lanes kept open beside it: never into these
  float y, threat;    // threat: how near it came while you were in its way
} car_t;
typedef struct {
  bool on;
  char kind;          // 'c' a coin, 'N' or 'S'
  int lane;
  float y;
} item_t;
typedef struct {
  fx_t fx;
  gin_t in;
  car_t cars[MAX_CARS];
  item_t items[MAX_ITEMS];
  float px, target_x, speed, scroll, dist, since_spawn, gap, clear_left, next_shift, next_coins, next_power;
  int open, was_open, score, bonus, closes, zone;
  bool shield;
  char power;         // the next capsule
  int64_t nitro_until, safe_until, t_close;
} world_t;
static world_t *W;

static int s_best = -1;
int game_road_best(void) { return game_best("road_best", &s_best); }

static float lane_mid(int lane) { return ROAD_L + lane * LANE_W + LANE_W / 2.0f; }

static void car_box(const car_t *c, float *x, float *w, float *h) {
  *w = c->truck ? TRUCK_W : CAR_W;
  *h = c->truck ? TRUCK_H : CAR_H;
  float mid = lane_mid(c->lane);
  if (c->to != c->lane) {  // it crosses over on the way down, so the time to react is a distance
    float u = (c->y + 4) / 38.0f;
    u = u < 0 ? 0 : u > 1 ? 1 : u;
    mid += (lane_mid(c->to) - mid) * u * u * (3 - 2 * u);
  }
  *x = mid - *w / 2.0f;
}

// ---- drawing

static void wheels(int x, int y, int w, int h) {
  gfx_fill(x, y + 3, 1, 5, 15);
  gfx_fill(x + w - 1, y + 3, 1, 5, 15);
  gfx_fill(x, y + h - 8, 1, 5, 15);
  gfx_fill(x + w - 1, y + h - 8, 1, 5, 15);
}

static void draw_player(int x, int y) {  // from above, nose up: solid, with dark windows
  wheels(x, y, CAR_W, CAR_H);
  gfx_fill(x + 2, y, CAR_W - 4, 1, 15);
  gfx_fill(x + 1, y + 1, CAR_W - 2, CAR_H - 2, 15);
  gfx_fill(x + 2, y + CAR_H - 1, CAR_W - 4, 1, 15);
  gfx_fill(x + 3, y + 5, CAR_W - 6, 3, 0);
  gfx_fill(x + 3, y + 14, CAR_W - 6, 2, 0);
  gfx_fill(x + 5, y + 9, 2, 4, 0);  // a stripe on the roof
  gfx_pixel(x + 2, y + 1, 0);
  gfx_pixel(x + CAR_W - 3, y + 1, 0);
}

static void draw_traffic(const car_t *c, int64_t now) {
  float fx, fw, fh;
  car_box(c, &fx, &fw, &fh);
  int x = (int)lroundf(fx), y = (int)lroundf(c->y), w = (int)fw, h = (int)fh;
  gfx_fill(x, y, w, h, 0);
  wheels(x, y, w, h);
  if (c->truck) {
    gfx_fill(x + 2, y, w - 4, 9, 15);
    gfx_fill(x + 4, y + 2, w - 8, 2, 0);
    gfx_frame(x + 1, y + 10, w - 2, h - 10, 15);
    game_dither(x + 3, y + 12, w - 6, h - 14, 0);
  } else {
    gfx_hline(x + 2, y, w - 4, 15);
    gfx_hline(x + 2, y + h - 1, w - 4, 15);
    gfx_fill(x + 1, y + 1, 1, h - 2, 15);
    gfx_fill(x + w - 2, y + 1, 1, h - 2, 15);
    gfx_fill(x + 3, y + 6, w - 6, 8, 15);
  }
  if (c->to != c->lane && ((now / 110000) & 1)) {  // signals: a blinking arrow beside it
    int d = c->to > c->lane ? 1 : -1, ax = d > 0 ? x + w + 2 : x - 3, ay = y + h - 6;
    for (int k = 0; k < 4; k++) gfx_fill(ax + d * k, ay - 3 + k, 1, 7 - 2 * k, 15);
  }
}

// One thing by the road, 16 px wide, `k` a hash of its row.
static void roadside(int zone, int x, int y, uint32_t k, bool left) {
  switch (zone) {
    case 0:  // the country: trees and bushes
      if (k % 3) {
        gfx_fill(x + 5, y + 2, 5, 1, 15), gfx_fill(x + 3, y + 3, 9, 5, 15), gfx_fill(x + 5, y + 8, 5, 1, 15);
        gfx_fill(x + 5, y + 4, 3, 1, 0), gfx_pixel(x + 5, y + 5, 0);  // light on one side
        gfx_fill(x + 7, y + 9, 1, 4, 15);
      } else {
        game_dither(x + 3, y + 4, 8, 4, 0);
        gfx_pixel(x + 12, y + 17, 15), gfx_pixel(x + 2, y + 21, 15);
      }
      break;
    case 1: {  // the city: roofs from above
      int h = 20 + (int)(k % 9);
      gfx_frame(x + 1, y, 14, h, 15);
      if (k & 16) gfx_frame(x + 4, y + 4, 6, 6, 15);
      else game_dither(x + 3, y + 3, 10, 5, 0);
      for (int j = 13; j < h - 3; j += 4) gfx_fill(x + 4, y + j, 3, 2, 15), gfx_fill(x + 9, y + j, 3, 2, 15);
      break;
    }
    case 2:  // the desert: cactus, stones
      if (k % 5 < 3) {
        gfx_fill(x + 7, y + 2, 2, 13, 15);
        gfx_fill(x + 3, y + 5, 1, 4, 15), gfx_fill(x + 3, y + 9, 4, 1, 15);
        gfx_fill(x + 12, y + 3, 1, 4, 15), gfx_fill(x + 9, y + 7, 4, 1, 15);
      }
      for (int j = 0; j < 4; j++) gfx_pixel(x + (int)((k >> (j * 4)) % 15), y + 17 + j * 3, 15);
      break;
    default:  // the bridge: posts at the edge, water below
      gfx_fill(left ? x + 13 : x, y, 3, 5, 15);
      for (int j = 0; j < 3; j++) {
        int wx = x + (int)((k >> (j * 5)) % 6), wy = y + 8 + j * 8;
        gfx_hline(wx + 1, wy, 3, 15), gfx_pixel(wx, wy + 1, 15), gfx_pixel(wx + 4, wy + 1, 15);
      }
  }
}

static int zone_of(long row) { return (int)(row / ZONE_ROWS) & 3; }

typedef enum { READY, PLAY, CRASH, OVER } state_t;

static void draw(state_t st, bool new_best, int64_t now, int64_t t_crash) {
  gfx_clear();
  long first = (long)(W->scroll / ROW) - GFX_H / ROW - 1;
  for (long r = first; r <= first + GFX_H / ROW + 2; r++) {
    if (r < -5) continue;
    int y = (int)(W->scroll - (float)r * ROW) - ROW;
    uint32_t k = (uint32_t)(r + 9) * 2654435761u;
    int z = zone_of(r < 0 ? 0 : r);
    roadside(z, 1, y, k >> 8, true);
    roadside(z, GFX_W - 17, y + (z == 3 || z == 1 ? 0 : ROW / 2), k >> 5, false);
  }
  int off = (int)fmodf(W->scroll, 2 * DASH);
  gfx_fill(ROAD_L - 2, 0, 1, GFX_H, 15);
  gfx_fill(ROAD_R + 1, 0, 1, GFX_H, 15);
  for (int l = 1; l < LANES; l++) {
    for (int y = off - 2 * DASH; y < GFX_H; y += 2 * DASH) gfx_fill(ROAD_L + l * LANE_W, y, 1, DASH, 15);
  }
  for (int i = 0; i < MAX_ITEMS; i++) {
    const item_t *it = &W->items[i];
    if (!it->on) continue;
    int x = (int)lane_mid(it->lane);
    if (it->kind == 'c') game_coin(x, (int)it->y, now + i * 50000);
    else game_capsule(x - 5, (int)it->y - 5, it->kind);
  }
  for (int i = 0; i < MAX_CARS; i++) {
    if (W->cars[i].on) draw_traffic(&W->cars[i], now);
  }
  bool nitro = now < W->nitro_until;
  bool hide = (st == CRASH && ((now - t_crash) / 120000) & 1) ||
              (st == PLAY && !nitro && now < W->safe_until && ((now / 90000) & 1));
  int x = (int)lroundf(W->px - CAR_W / 2.0f);
  if (st != OVER && !hide) {
    draw_player(x, PLAYER_Y);
    if (nitro) {  // flames, and lines of speed
      int f = 4 + (int)((now / 40000) % 4);
      gfx_fill(x + 3, PLAYER_Y + CAR_H, 2, f, 15), gfx_fill(x + 7, PLAYER_Y + CAR_H, 2, 7 - f / 2, 15);
      for (int k = 0; k < 5; k++) {
        int ly = (int)((now / 2500 + k * 47) % 150) - 20;
        gfx_fill(ROAD_L + 6 + (k * 53) % 112, ly, 1, 14, 15);
      }
    }
    if (W->shield) {
      for (int k = 0; k < 28; k++) {
        float a = k * 0.2244f + now / 900000.0f;
        if (k % 3 != 2) gfx_pixel(x + 6 + (int)lroundf(11 * cosf(a)), PLAYER_Y + 10 + (int)lroundf(14 * sinf(a)), 15);
      }
    }
  }
  fx_draw(&W->fx, now);
  char s[24];
  if (st != READY) {
    snprintf(s, sizeof s, "%d", W->score);
    gfx_fill(ROAD_L, 0, gfx_text_width(&font_small, s) + 4, 13, 0);
    gfx_text(&font_small, ROAD_L + 2, 0, s, 15, GFX_LEFT);
  }
  if (st == READY || st == OVER) game_card(38, 62);
  if (st == READY) {
    gfx_text(&font_medium, GFX_W / 2, 38, "Highway", 15, GFX_CENTER);
    gfx_text(&font_small, GFX_W / 2, 58, "tap to start, slide to steer", 15, GFX_CENTER);
    gfx_text(&font_small, GFX_W / 2, 69, "close calls pay", 15, GFX_CENTER);
    snprintf(s, sizeof s, "best %d", s_best);
    gfx_text(&font_small, GFX_W / 2, 82, s, 15, GFX_CENTER);
  } else if (st == OVER) {
    gfx_text(&font_medium, GFX_W / 2, 38, new_best ? "New best!" : "Crashed", 15, GFX_CENTER);
    snprintf(s, sizeof s, "%d", W->score);
    gfx_text(&font_medium, GFX_W / 2, 56, s, 15, GFX_CENTER);
    gfx_text(&font_small, GFX_W / 2, 75, "tap to drive again", 15, GFX_CENTER);
    gfx_text(&font_small, GFX_W / 2, 86, "hold the middle to leave", 15, GFX_CENTER);
  }
}

// ---- the game

static void begin(void) {
  memset(W->cars, 0, sizeof W->cars);
  memset(W->items, 0, sizeof W->items);
  W->speed = SPEED0;
  W->scroll = W->dist = W->since_spawn = W->clear_left = 0;
  W->score = W->bonus = W->closes = W->zone = 0;
  W->gap = 40;
  W->px = W->target_x = lane_mid(1);
  W->open = W->was_open = 1;
  W->next_shift = 150;
  W->next_coins = 60;
  W->next_power = 700;
  W->power = 'N';
  W->shield = false;
  W->nitro_until = W->safe_until = W->t_close = 0;
}

static bool add_item(char kind, int lane, float y) {
  for (int i = 0; i < MAX_ITEMS; i++) {
    if (W->items[i].on) continue;
    W->items[i] = (item_t){true, kind, lane, y};
    return true;
  }
  return false;
}

static bool lane_clear(int lane, float from, float to) {
  for (int i = 0; i < MAX_CARS; i++) {
    const car_t *c = &W->cars[i];
    float h = c->truck ? TRUCK_H : CAR_H;
    if (c->on && (c->lane == lane || c->to == lane) && c->y + h > from && c->y < to) return false;
  }
  return true;
}

static int my_lane(void) {
  int l = (int)((W->px - ROAD_L) / LANE_W);
  return l < 0 ? 0 : l >= LANES ? LANES - 1 : l;
}

static uint8_t open_mask(void) {
  return (uint8_t)(1u << W->open | (W->clear_left > 0 ? 1u << W->was_open : 0));
}

static void spawn_car(void) {
  bool used[LANES] = {false};
  uint8_t safe = open_mask();
  for (int l = 0; l < LANES; l++) used[l] = safe >> l & 1;
  int mine = my_lane();
  bool way_out = false;  // your lane only with a clear lane beside you
  for (int d = -1; d <= 1; d += 2) {
    int l = mine + d;
    if (l >= 0 && l < LANES && lane_clear(l, 20.0f, PLAYER_Y + CAR_H + 4)) way_out = true;
  }
  if (!way_out) used[mine] = true;
  for (int i = 0; i < MAX_CARS; i++) {
    const car_t *c = &W->cars[i];
    if (c->on && c->y < 4.0f + CAR_H) used[c->lane] = used[c->to] = true;
  }
  int n = 0, slot = -1;
  for (int l = 0; l < LANES; l++) n += !used[l];
  for (int i = 0; i < MAX_CARS && slot < 0; i++) if (!W->cars[i].on) slot = i;
  if (slot < 0 || !n) return;
  int pick = (int)(esp_random() % n), lane = 0;
  for (; lane < LANES; lane++) {
    if (!used[lane] && pick-- == 0) break;
  }
  bool truck = esp_random() % 5 == 0;
  car_t c = {true, truck, lane, lane, safe, -(float)(truck ? TRUCK_H : CAR_H), 999};
  if (!truck && W->score > TURN_FROM && esp_random() % 100 < 28) {  // this one will change lanes
    int d = esp_random() & 1 ? 1 : -1;
    for (int k = 0; k < 2 && c.to == c.lane; k++, d = -d) {
      int to = lane + d;
      if (to < 0 || to >= LANES || used[to] || to == mine || !lane_clear(to, -60, 80)) continue;
      c.to = to;
    }
  }
  W->cars[slot] = c;
  W->since_spawn = 0;
  float g = 64.0f - 26.0f * (W->speed - SPEED0) / (SPEED_MAX - SPEED0);  // closer as it speeds up
  W->gap = g * frand(0.55f, 1.55f);
}

// One step of a drive; true when it ends in a crash.
static bool step(void) {
  fx_t *fx = &W->fx;
  const gin_t *in = &W->in;
  int64_t now = in->now;
  float dt = in->dt;
  bool nitro = now < W->nitro_until;
  if (in->finger >= 0) {
    int lane = (int)(in->finger * LANES);
    W->target_x = lane_mid(lane > LANES - 1 ? LANES - 1 : lane);
  }
  W->px += (W->target_x - W->px) * (1.0f - expf(-dt * 18.0f));  // over in ~0.2 s
  W->speed = fminf(SPEED_MAX, W->speed + SPEED_UP * dt);
  float v = W->speed * (nitro ? 1.6f : 1.0f), tv = v * TRAFFIC * dt;
  W->scroll += v * dt;
  W->dist += v * dt;
  W->score = (int)(W->dist / 10) + W->bonus;
  int z = zone_of((long)(W->scroll / ROW));
  if (z != W->zone) {
    static const char *const NAME[4] = {"country", "city", "desert", "bridge"};
    W->zone = z;
    fx_pop(fx, now, GFX_W / 2, 50, NAME[z]);
  }

  // the open lane moves now and then, to a neighbour, both kept clear for a stretch
  W->clear_left -= tv;
  W->next_shift -= tv;
  if (W->next_shift <= 0 && W->clear_left <= 0) {
    W->was_open = W->open;
    W->open += (W->open == 0 || (W->open < LANES - 1 && esp_random() & 1)) ? 1 : -1;
    W->clear_left = SHIFT_CLEAR;
    W->next_shift = SHIFT_CLEAR + 120 + frand(0, 200);
  }
  W->since_spawn += tv;
  if (W->since_spawn >= W->gap) spawn_car();
  W->next_power -= tv;
  W->next_coins -= tv;
  if (W->next_power <= 0) {
    if (W->power == 'S' && W->shield) W->power = 'N';
    if (add_item(W->power, W->open, -8)) {
      W->power = W->power == 'N' ? 'S' : 'N';
      W->next_power = frand(900, 1300);
      W->next_coins = fmaxf(W->next_coins, 40);
    }
  } else if (W->next_coins <= 0) {  // a row of coins along the open lane
    for (int k = 0; k < 4; k++) add_item('c', W->open, -6 - k * 14.0f);
    W->next_coins = frand(120, 240);
  }

  float half = CAR_W / 2.0f, pl = W->px - half + 1, pr = W->px + half - 1;
  for (int i = 0; i < MAX_ITEMS; i++) {
    item_t *it = &W->items[i];
    if (!it->on) continue;
    it->y += tv;
    float x = lane_mid(it->lane);
    if (it->y > PLAYER_Y - 4 && it->y < PLAYER_Y + CAR_H + 4 && fabsf(x - W->px) < 12) {
      it->on = false;
      if (it->kind == 'c') {
        W->bonus += 10;
        fx_burst(fx, now, x, it->y, 4, 45, 0);
      } else if (it->kind == 'S') {
        W->shield = true;
        fx_pop(fx, now, W->px, PLAYER_Y - 24, "shield");
      } else {
        W->nitro_until = now + NITRO_US;
        W->safe_until = W->nitro_until + SAFE_US;
        fx_pop(fx, now, W->px, PLAYER_Y - 24, "nitro!");
      }
      if (it->kind != 'c') ESP_LOGI(TAG, "capsule %c", it->kind);
    } else if (it->y > GFX_H + 6) {
      it->on = false;
    }
  }

  uint8_t safe = open_mask();
  for (int i = 0; i < MAX_CARS; i++) {
    car_t *c = &W->cars[i];
    if (!c->on) continue;
    c->y += tv;
    if (c->y < 8) {
      c->safe |= safe;
      if (c->to != c->lane && (c->safe >> c->to & 1) && c->y < -4) c->to = c->lane;  // stays after all
    }
    if (c->y > GFX_H) {
      c->on = false;
      continue;
    }
    float x, w, h;
    car_box(c, &x, &w, &h);
    bool across = pr > x && pl < x + w;
    float ahead = PLAYER_Y - (c->y + h);
    if (across && ahead > 0) c->threat = ahead;
    if (!across && c->threat < CLOSE_PX && ahead < CLOSE_PX) {  // out of its way just in time
      c->threat = 999;
      if (now - W->t_close > 4000000) W->closes = 0;
      W->t_close = now;
      if (W->closes < 4) W->closes++;
      int pts = 25 * W->closes;
      W->bonus += pts;
      char s[16];
      snprintf(s, sizeof s, "close +%d", pts);
      fx_pop(fx, now, W->px, PLAYER_Y - 24, s);
    }
    if (!across || PLAYER_Y + CAR_H - 1 <= c->y || PLAYER_Y + 1 >= c->y + h) continue;
    if (nitro) {  // smashed out of the way
      c->on = false;
      W->bonus += 30;
      fx_burst(fx, now, x + w / 2, c->y + h / 2, 14, 120, 0);
      fx_shake(fx, now, 120);
      continue;
    }
    if (now < W->safe_until) continue;
    fx_burst(fx, now, W->px, PLAYER_Y + 4, 24, 95, 0);
    fx_shake(fx, now, 260);
    if (!W->shield) return true;
    W->shield = false;
    c->on = false;
    W->safe_until = now + SAFE_US;
  }
  return false;
}

void game_road(QueueHandle_t q, uint8_t *fb, void (*show)(const uint8_t *fb)) {
  game_road_best();
  W = heap_caps_calloc(1, sizeof *W, MALLOC_CAP_SPIRAM);
  if (!W) return;
  gin_init(&W->in);
  begin();
  state_t st = READY;
  bool new_best = false;
  int64_t t_crash = 0, t_over = 0;
  ESP_LOGI(TAG, "Highway");
  while (gin_step(&W->in, q, st == READY || st == OVER)) {
    int64_t now = W->in.now;
    if ((st == READY && W->in.tap) || (st == OVER && gin_again(&W->in, t_over))) {
      begin();
      new_best = false;
      st = PLAY;
    } else if (st == READY) {
      W->scroll += SPEED0 * 0.5f * W->in.dt;  // the start screen idles along
    } else if (st == PLAY && step()) {
      st = CRASH;
      t_crash = now;
    } else if (st == CRASH && now - t_crash > 900000) {
      st = OVER;
      t_over = now;
      gin_over(&W->in);
      if (W->score > s_best) {
        game_save_best("road_best", &s_best, W->score);
        new_best = true;
      }
      ESP_LOGI(TAG, "over at %d (best %d)", W->score, s_best);
    }
    fx_step(&W->fx, now, W->in.dt);
    gfx_bind(fb);
    draw(st, new_best, now, t_crash);
    fx_shake_frame(&W->fx, now, fb);
    show(fb);
    vTaskDelay(pdMS_TO_TICKS(12));
  }
  ESP_LOGI(TAG, "left, best %d", s_best);
  free(W);
  W = NULL;
}
