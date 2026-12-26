// Robo Run (games.h): an endless side-scroller for the 1-bit panel. The robot stays at the left;
// the ground, obstacles, coins and a skyline scroll past, faster as the run goes on. A touch
// jumps the moment it lands (letting go while rising cuts the jump short); a second touch in the
// air fires the jets once for another lift. Crates, pits and drones end the run unless the robot
// carries a shield. Coins are worth more the longer the chain. Day turns to night and back.
#include "games.h"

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
#include "gfx.h"

static const char *TAG = "game";

#define GROUND 108      // the ground line
#define ROBOT_X 20
#define ROBOT_MID 6      // the robot's middle, from its left edge
#define GRAVITY 1500.0f  // px/s2
#define JUMP_V 400.0f    // px/s up at take-off (a full jump ~53 px)
#define JET_V 330.0f     // the second jump, in the air
#define CUT_V 160.0f     // letting go while rising caps the climb at this
#define SPEED0 85.0f     // px/s at the start
#define SPEED_MAX 250.0f
#define SPEED_UP 3.0f    // px/s gained every second
#define BUFFER_US 120000 // a touch this long before landing still jumps
#define COYOTE_US 70000  // and this long after running off an edge
#define SAFE_US 1200000  // untouchable after the shield went
#define MAX_OBST 5
#define MAX_COINS 14
#define PHASE 500        // points to the next time of day

// --------------------------------------------------------------------------- art

static const char *const ROBOT[] = {  // 13 x 12, the legs below
    "......#......", "......#......", "...#######...", "..#.......#..", "..#.##.##.#..",
    "..#.......#..", "...#######...", ".....###.....", "..#########..", ".##.#####.##.",
    "#...#####...#", "....#####....",
};
static const char *const LEGS[3][3] = {
    {"....#...#....", "...#.....#...", "..##.....##.."},  // stride
    {"....#...#....", "....#...#....", "...##...##..."},  // together
    {"....#...#....", "...##...##...", "............."},  // in the air
};
static const char *const DRONE[2][7] = {
    {"###........###", ".#####..#####.", "......##......", "....######....", "...#.####.#...",
     "....######....", "....#....#...."},
    {".#..........#.", ".#####..#####.", "......##......", "....######....", "...#.####.#...",
     "....######....", "....#....#...."},
};
static const char *const CLOUD[] = {
    ".....###.........", "...##...##.###...", "..#.......#...#..", ".#.............##",
    "#................#", ".################.",
};
static const char *const MOON[] = {
    "...####..", ".###.....", ".##......", "###......", "###......", "###......", ".##......", ".###.....", "...####..",
};
static const char *const SUN[] = {
    ".....#.....", ".#...#...#.", "..#.....#..", "....###....", "...#...#...", "##.#...#.##",
    "...#...#...", "....###....", "..#.....#..", ".#...#...#.", ".....#.....",
};

static void crate(int x, int y) {  // 11 x 11, a box with a cross brace
  gfx_fill(x, y, 11, 11, 0);
  gfx_frame(x, y, 11, 11, 15);
  for (int i = 2; i < 9; i++) {
    gfx_pixel(x + i, y + i, 15);
    gfx_pixel(x + 10 - i, y + i, 15);
  }
}

// --------------------------------------------------------------------------- the world

typedef enum { O_CRATE, O_WIDE, O_STACK, O_TALL, O_DRONE, O_PIT } kind_t;
typedef struct {
  bool on;
  kind_t kind;
  float x;
  int w;  // a pit's width
} obst_t;
typedef struct {
  bool on;
  float x, h;  // h: its middle above the ground
} coin_t;
typedef struct {
  fx_t fx;
  gin_t in;
  obst_t ob[MAX_OBST];
  coin_t coins[MAX_COINS];
  float y, vy, speed, dist, next_gap, cloud[2], shield_x, shield_h, to_shield;
  int bonus, chain, score, phase;
  bool jet_left, held, shield, falling;
  int64_t t_buffer, t_ground, safe_until;
} world_t;
static world_t *W;

static int s_best = -1;
int game_run_best(void) { return game_best("run_best", &s_best); }

static void obst_box(const obst_t *o, int *x, int *y, int *w, int *h) {
  *x = (int)lroundf(o->x);
  *w = o->kind == O_WIDE ? 22 : o->kind == O_DRONE ? 14 : o->kind == O_PIT ? o->w : 11;
  *h = o->kind == O_STACK ? 21 : o->kind == O_TALL ? 31 : o->kind == O_DRONE ? 7 : o->kind == O_PIT ? 0 : 11;
  *y = o->kind == O_DRONE ? GROUND - 31 : GROUND - *h;
}

static void add_coin(float x, float h) {
  for (int i = 0; i < MAX_COINS; i++) {
    if (W->coins[i].on) continue;
    W->coins[i] = (coin_t){true, x, h};
    return;
  }
}

static void spawn(void) {
  obst_t *o = NULL;
  for (int i = 0; i < MAX_OBST && !o; i++) {
    if (!W->ob[i].on) o = &W->ob[i];
  }
  if (!o) return;
  uint32_t r = esp_random() % 100;
  int s = W->score;
  o->kind = r < 26 ? O_CRATE : r < 44 ? O_WIDE : r < 60 ? O_STACK : r < 68 ? O_TALL : r < 84 ? O_PIT : O_DRONE;
  if (s < 60) o->kind = O_CRATE;  // an easy start
  if (s < 150 && o->kind > O_WIDE) o->kind = O_WIDE;
  if (s < 400 && o->kind == O_TALL) o->kind = O_STACK;
  o->x = 164;
  o->w = (int)fminf(48, W->speed * frand(0.22f, 0.30f));
  o->on = true;
  int bx, by, bw, bh;
  obst_box(o, &bx, &by, &bw, &bh);
  float mid = o->x + bw / 2.0f, step = 9 + W->speed * 0.045f;
  uint32_t c = esp_random() % 100;
  if (o->kind == O_DRONE) {  // a row underneath: stay down
    if (c < 70) for (int i = 0; i < 4; i++) add_coin(mid + (i - 1.5f) * 9, 7);
  } else if (c < 55) {       // an arc over it, along the jump
    static const int8_t up[5] = {-13, -4, 0, -4, -13};
    for (int i = 0; i < 5; i++) add_coin(mid + (i - 2) * step, bh + 32 + up[i] * 0.8f);
  } else if (c < 68 && s > 150) {  // high above: worth the jets
    for (int i = 0; i < 3; i++) add_coin(mid + (i - 1) * 9, 74);
  }
  // room to land and jump again: grows with the speed
  W->next_gap = W->speed * 0.72f + 42 + frand(0, 85) + (o->kind == O_PIT ? o->w : 0);
}

// --------------------------------------------------------------------------- drawing

static bool over_pit(float mid) {
  for (int i = 0; i < MAX_OBST; i++) {
    const obst_t *o = &W->ob[i];
    if (o->on && o->kind == O_PIT && mid > o->x + 1 && mid < o->x + o->w - 1) return true;
  }
  return false;
}

static void draw_ground(void) {
  int off = (int)W->dist;
  gfx_hline(0, GROUND, GFX_W, 15);
  for (int x = -(off % 23); x < GFX_W; x += 23) gfx_fill(x, GROUND, 2, 1, 0);  // joints
  for (int x = -(off % 37); x < GFX_W; x += 37) {  // pebbles
    gfx_hline(x + 5, GROUND + 4, 3, 15);
    gfx_pixel(x + 19, GROUND + 8, 15);
    gfx_hline(x + 28, GROUND + 6, 2, 15);
  }
  for (int i = 0; i < MAX_OBST; i++) {
    const obst_t *o = &W->ob[i];
    if (!o->on || o->kind != O_PIT) continue;
    int x = (int)lroundf(o->x);
    gfx_fill(x, GROUND, o->w, GFX_H - GROUND, 0);
    gfx_fill(x - 1, GROUND, 1, GFX_H - GROUND, 15);
    gfx_fill(x + o->w, GROUND, 1, GFX_H - GROUND, 15);
    for (int k = 3; k < o->w - 2; k += 6) {  // spikes at the bottom
      gfx_fill(x + k, GFX_H - 3, 1, 3, 15);
      gfx_fill(x + k - 1, GFX_H - 1, 3, 1, 15);
    }
  }
}

static void draw_obst(const obst_t *o, int64_t now) {
  int x, y, w, h;
  obst_box(o, &x, &y, &w, &h);
  switch (o->kind) {
    case O_WIDE: crate(x + 11, y); crate(x, y); break;
    case O_CRATE: case O_STACK: case O_TALL:
      for (int k = 0; k * 10 + 11 <= h; k++) crate(x, y + k * 10);
      break;
    case O_DRONE: game_sprite(DRONE[(now / 60000) & 1], 7, x, y); break;
    case O_PIT: break;
  }
}

static void draw_robot(bool dead, bool running, int64_t now) {
  int ry = GROUND - 15 - (int)lroundf(W->y);
  gfx_fill(ROBOT_X + 2, ry + 2, 9, 10, 0);  // stands clear of the skyline
  game_sprite(ROBOT, 12, ROBOT_X, ry);
  if (dead) {  // crossed-out eyes
    gfx_fill(ROBOT_X + 3, ry + 4, 7, 1, 0);
    for (int e = 0; e < 2; e++) {
      int ex = ROBOT_X + 4 + 3 * e;
      gfx_pixel(ex, ry + 3, 15), gfx_pixel(ex + 1, ry + 5, 15), gfx_pixel(ex + 1, ry + 3, 15), gfx_pixel(ex, ry + 5, 15);
    }
  } else if ((now / 100000) % 31 == 0) {  // blinks
    gfx_fill(ROBOT_X + 4, ry + 4, 5, 1, 0);
  }
  int legs = W->y != 0 ? 2 : running ? (int)(W->dist / 9) & 1 : 1;
  game_sprite(LEGS[legs], 3, ROBOT_X, ry + 12);
  if (W->shield) {  // a bubble, dotted and turning
    for (int k = 0; k < 24; k++) {
      float a = k * 0.2618f + now / 900000.0f;
      if (k % 3 != 2) gfx_pixel(ROBOT_X + 6 + (int)lroundf(12 * cosf(a)), ry + 7 + (int)lroundf(12 * sinf(a)), 15);
    }
  }
}

// --------------------------------------------------------------------------- the game

typedef enum { READY, PLAY, OVER } state_t;

static void begin(void) {
  memset(W->ob, 0, sizeof W->ob);
  memset(W->coins, 0, sizeof W->coins);
  W->y = W->vy = W->dist = 0;
  W->speed = SPEED0;
  W->next_gap = 30;
  W->bonus = W->chain = W->score = W->phase = 0;
  W->jet_left = W->held = W->shield = W->falling = false;
  W->t_buffer = W->t_ground = W->safe_until = 0;
  W->shield_x = -100;
  W->to_shield = 1400;
}

// One step of a run; true when it ends.
static bool step(void) {
  fx_t *fx = &W->fx;
  const gin_t *in = &W->in;
  int64_t now = in->now;
  float dt = in->dt;
  bool ground = W->y == 0 && !W->falling;
  if (ground) W->t_ground = now;
  if (in->press) W->t_buffer = now;
  bool wants = W->t_buffer && now - W->t_buffer < BUFFER_US;
  if (wants && now - W->t_ground < COYOTE_US && W->vy <= 0) {  // a jump from the ground
    W->y = fmaxf(W->y, 0.01f);
    W->vy = JUMP_V;
    W->held = W->jet_left = true;
    W->falling = false;
    W->t_buffer = W->t_ground = 0;
    for (int i = 0; i < 4; i++) fx_puff(fx, now, ROBOT_X + 4, GROUND - 1, frand(-60, -10), frand(-25, -5), 260);
  } else if (in->press && !ground && W->jet_left && !W->falling) {  // the jets, once
    W->vy = JET_V;
    W->held = true;
    W->jet_left = false;
    W->t_buffer = 0;
    for (int i = 0; i < 9; i++) {
      fx_puff(fx, now, ROBOT_X + 3 + (i % 2) * 6, GROUND - W->y, frand(-40, 5), frand(50, 120), 300);
    }
  }
  if (W->held && !in->down) {
    W->held = false;
    if (W->vy > CUT_V) W->vy = CUT_V;  // a short hop
  }
  if (W->y != 0 || W->vy > 0 || W->falling) {
    W->y += W->vy * dt;
    W->vy -= GRAVITY * dt;
    if (W->y <= 0 && !W->falling) {
      if (over_pit(ROBOT_X + ROBOT_MID)) {
        W->falling = now - W->t_ground > COYOTE_US;
      } else {
        W->y = W->vy = 0;
        W->held = false;
        for (int i = 0; i < 3; i++) fx_puff(fx, now, ROBOT_X + 2 + i * 4, GROUND - 1, frand(-70, -20), frand(-20, -4), 220);
      }
    }
  } else if (over_pit(ROBOT_X + ROBOT_MID)) {  // ran off the edge
    W->y = -0.01f;
    W->vy = 0;
    W->jet_left = false;
  }
  if (W->y < 0 && !W->falling && now - W->t_ground > COYOTE_US) W->falling = true;

  // the world moves
  float dx = W->speed * dt;
  W->dist += dx;
  W->speed = fminf(SPEED_MAX, W->speed + SPEED_UP * dt);
  int score = (int)(W->dist / 8) + W->bonus;
  if (score / PHASE != W->phase) {
    W->phase = score / PHASE;
    char s[16];
    snprintf(s, sizeof s, "%d!", W->phase * PHASE);
    fx_pop(fx, now, GFX_W / 2, 40, s);
  }
  W->score = score;
  for (int i = 0; i < 2; i++) {
    W->cloud[i] -= dx * 0.25f;
    if (W->cloud[i] < -20) W->cloud[i] = 160 + frand(0, 60);
  }
  for (int i = 0; i < MAX_OBST; i++) {
    obst_t *o = &W->ob[i];
    if (!o->on) continue;
    o->x -= dx * (o->kind == O_DRONE ? 1.15f : 1.0f);
    if (o->x < -52) o->on = false;
  }
  W->next_gap -= dx;
  if (W->next_gap <= 0) spawn();

  // coins, worth more in a chain; missing one ends it
  float feet = W->y;
  for (int i = 0; i < MAX_COINS; i++) {
    coin_t *c = &W->coins[i];
    if (!c->on) continue;
    c->x -= dx;
    if (c->x > ROBOT_X - 1 && c->x < ROBOT_X + 14 && c->h > feet - 2 && c->h < feet + 18) {
      c->on = false;
      W->chain++;
      int pts = 5 + 5 * (W->chain / 5 > 3 ? 3 : W->chain / 5);
      W->bonus += pts;
      fx_burst(fx, now, c->x, GROUND - c->h, 4, 45, 0);
      if (W->chain % 5 == 0) {
        char s[16];
        snprintf(s, sizeof s, "x%d", W->chain / 5 + 1 > 4 ? 4 : W->chain / 5 + 1);
        fx_pop(fx, now, ROBOT_X + 16, GROUND - feet - 34, s);
      }
    } else if (c->x < -4) {
      c->on = false;
      W->chain = 0;
    }
  }

  // the shield, now and then, where a jump reaches it
  if (W->shield_x > -20) {
    W->shield_x -= dx;
    if (W->shield_x < ROBOT_X + 12 && W->shield_x + 11 > ROBOT_X + 1 && W->shield_h + 11 > feet && W->shield_h < feet + 15) {
      W->shield = true;
      W->shield_x = -100;
      fx_pop(fx, now, ROBOT_X + 20, GROUND - feet - 34, "shield");
      ESP_LOGI(TAG, "shield");
    }
  } else if (!W->shield && (W->to_shield -= dx) <= 0) {
    W->to_shield = frand(2600, 4200);
    W->shield_x = 170;
    W->shield_h = 40;
  }

  // hits (a little forgiving: the robot's box is inset)
  if (W->falling && W->y < -22) return true;
  if (W->falling || now < W->safe_until) return false;
  int ry = GROUND - 15 - (int)W->y;
  for (int i = 0; i < MAX_OBST; i++) {
    obst_t *o = &W->ob[i];
    if (!o->on || o->kind == O_PIT) continue;
    int ox, oy, ow, oh;
    obst_box(o, &ox, &oy, &ow, &oh);
    if (ROBOT_X + 3 >= ox + ow - 1 || ROBOT_X + 10 <= ox + 1 || ry + 2 >= oy + oh - 1 || ry + 14 <= oy + 1) continue;
    fx_burst(fx, now, ox + ow / 2.0f, oy + oh / 2.0f, 16, 110, 260);
    fx_shake(fx, now, 220);
    if (!W->shield) return true;
    W->shield = false;  // it takes the hit; the obstacle goes
    W->safe_until = now + SAFE_US;
    o->on = false;
  }
  return false;
}

static void draw(state_t st, bool new_best, int64_t now) {
  gfx_clear();
  bool night = W->phase & 1;
  if (night) {
    game_sprite(MOON, 9, 128, 20);
    game_stars(16, 46, now);
  } else {
    game_sprite(SUN, 11, 128, 19);
    for (int i = 0; i < 2; i++) game_sprite(CLOUD, 6, (int)W->cloud[i], i ? 42 : 26);
  }
  game_skyline(W->dist * 0.18f, GROUND, night);
  draw_ground();
  for (int i = 0; i < MAX_OBST; i++) {
    if (W->ob[i].on) draw_obst(&W->ob[i], now);
  }
  for (int i = 0; i < MAX_COINS; i++) {
    if (W->coins[i].on) game_coin((int)lroundf(W->coins[i].x), GROUND - (int)W->coins[i].h, now + i * 70000);
  }
  if (W->shield_x > -20) game_capsule((int)W->shield_x, GROUND - (int)W->shield_h - 11, 'S');
  if (now >= W->safe_until || ((now / 90000) & 1)) draw_robot(st == OVER, st == PLAY, now);
  fx_draw(&W->fx, now);
  char s[24];
  if (st == READY) {
    game_card(0, 62);
    gfx_text(&font_medium, GFX_W / 2, 4, "Robo Run", 15, GFX_CENTER);
    gfx_text(&font_small, GFX_W / 2, 25, "touch: jump", 15, GFX_CENTER);
    gfx_text(&font_small, GFX_W / 2, 35, "again in the air: jets", 15, GFX_CENTER);
    snprintf(s, sizeof s, "best %d", s_best);
    gfx_text(&font_small, GFX_W / 2, 47, s, 15, GFX_CENTER);
    return;
  }
  snprintf(s, sizeof s, "%d", W->score);
  gfx_text(&font_small, 2, 1, s, 15, GFX_LEFT);
  snprintf(s, sizeof s, "best %d", s_best > W->score ? s_best : W->score);
  gfx_text(&font_small, GFX_W - 2, 1, s, 15, GFX_RIGHT);
  if (st == OVER) {
    game_card(16, 58);
    gfx_text(&font_medium, GFX_W / 2, 16, new_best ? "New best!" : "Game over", 15, GFX_CENTER);
    snprintf(s, sizeof s, "%d", W->score);
    gfx_text(&font_medium, GFX_W / 2, 34, s, 15, GFX_CENTER);
    gfx_text(&font_small, GFX_W / 2, 52, "tap to run again", 15, GFX_CENTER);
    gfx_text(&font_small, GFX_W / 2, 62, "hold the middle to leave", 15, GFX_CENTER);
  }
}

void game_run(QueueHandle_t q, uint8_t *fb, void (*show)(const uint8_t *fb)) {
  game_run_best();
  W = heap_caps_calloc(1, sizeof *W, MALLOC_CAP_SPIRAM);
  if (!W) return;
  gin_init(&W->in);
  begin();
  W->cloud[0] = 40, W->cloud[1] = 112;
  state_t st = READY;
  bool new_best = false;
  int64_t t_over = 0;
  ESP_LOGI(TAG, "Robo Run");
  while (gin_step(&W->in, q, st != PLAY)) {
    if ((st == READY && W->in.tap) || (st == OVER && gin_again(&W->in, t_over))) {
      begin();
      new_best = false;
      st = PLAY;
    } else if (st == PLAY && step()) {
      st = OVER;
      t_over = W->in.now;
      gin_over(&W->in);
      if (W->score > s_best) {
        game_save_best("run_best", &s_best, W->score);
        new_best = true;
      }
      ESP_LOGI(TAG, "over at %d (best %d)", W->score, s_best);
    }
    fx_step(&W->fx, W->in.now, W->in.dt);
    gfx_bind(fb);
    draw(st, new_best, W->in.now);
    fx_shake_frame(&W->fx, W->in.now, fb);
    show(fb);
    vTaskDelay(pdMS_TO_TICKS(12));
  }
  ESP_LOGI(TAG, "left, best %d", s_best);
  free(W);
  W = NULL;
}
