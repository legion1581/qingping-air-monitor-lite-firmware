// Bounce Ball (games.h): a paddle under the finger, a ball and a wall of bricks for the 1-bit
// panel. Every level has its own wall; solid bricks take two hits. Broken bricks now and then
// drop a capsule for the paddle to catch: W a wider paddle, M more balls, S slower balls, F a
// fireball that goes straight through bricks, + another ball in reserve. Bricks broken without
// the ball coming back to the paddle count more and more. Where the ball meets the paddle sets
// the angle it leaves at.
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

static const char *TAG = "ball";

#define TOP 13          // the play field starts under the score line
#define COLS 8
#define ROWS 6
#define BRICK_W 18
#define BRICK_H 6
#define BRICK_X0 1
#define BRICK_Y0 18
#define BRICK_DX 20
#define BRICK_DY 8
#define PADDLE_Y 119
#define BALL 4          // the ball is BALL x BALL, corners off
#define MAX_BALLS 4
#define MAX_CAPS 3
#define TRAIL 5
#define SPEED0 78.0f    // px/s on level 1
#define SPEED_LEVEL 7.0f
#define SPEED_HIT 1.2f  // each paddle hit
#define SPEED_MAX 175.0f
#define MAX_ANGLE 1.05f // radians from straight up at the paddle's edge
#define SERVE_US 1300000
#define LIVES 3
#define LIVES_MAX 5
#define DROP_PCT 17     // bricks that leave a capsule
#define WIDE_S 14.0f
#define SLOW_S 9.0f
#define FIRE_S 5.0f

// '#' a brick, '=' one that takes two hits
static const char *const WALLS[][ROWS] = {
    {"........", "########", "########", "########", "........", "........"},
    {"...##...", "..####..", ".######.", "########", "........", "........"},
    {"#.#.#.#.", ".#.#.#.#", "#.#.#.#.", ".#.#.#.#", "#.#.#.#.", "........"},
    {"##.==.##", "##.##.##", "##.##.##", "##.##.##", "##.==.##", "........"},
    {".##..##.", "########", "###==###", ".######.", "..####..", "...##..."},
    {"========", "........", "########", "........", "########", "........"},
    {"#......#", "##....##", "###==###", "###==###", "##....##", "#......#"},
    {".=####=.", "#..##..#", "########", "#.####.#", "##....##", ".=####=."},
    {"=#=#=#=#", "#.#..#.#", "=#=##=#=", "#.#..#.#", "=#=#=#=#", "........"},
};
#define N_WALLS ((int)(sizeof WALLS / sizeof WALLS[0]))

typedef struct {
  bool on;
  float x, y, vx, vy;
  float tx[TRAIL], ty[TRAIL];
} ball_t;
typedef struct {
  bool on;
  char kind;
  float x, y;
} cap_t;
typedef struct {
  fx_t fx;
  gin_t in;
  uint8_t hp[ROWS][COLS];
  ball_t balls[MAX_BALLS];
  cap_t caps[MAX_CAPS];
  float px, pw, speed, wide, slow, fire, t_trail;
  int level, lives, score, left, combo;
  int64_t t_serve, t_flash, t_wall;
} world_t;
static world_t *W;

static int s_best = -1;
int game_ball_best(void) { return game_best("ball_best", &s_best); }

typedef enum { READY, SERVE, PLAY, OVER } state_t;

static void build_wall(void) {
  const char *const *p = WALLS[(W->level - 1) % N_WALLS];
  W->left = 0;
  for (int r = 0; r < ROWS; r++) {
    for (int c = 0; c < COLS; c++) {
      W->hp[r][c] = p[r][c] == '=' ? 2 : p[r][c] == '#' ? 1 : 0;
      if (W->hp[r][c]) W->left++;
    }
  }
  W->t_wall = W->in.now;
}

static void serve(void) {
  memset(W->balls, 0, sizeof W->balls);
  memset(W->caps, 0, sizeof W->caps);
  W->balls[0].on = true;
  W->wide = W->slow = W->fire = 0;
  W->combo = 0;
  W->t_serve = W->in.now;
}

static float level_speed(void) { return fminf(SPEED_MAX - 25, SPEED0 + SPEED_LEVEL * (W->level - 1)); }

static void launch(ball_t *b, float angle) {
  b->vx = W->speed * sinf(angle);
  b->vy = -W->speed * cosf(angle);
  for (int i = 0; i < TRAIL; i++) b->tx[i] = b->x, b->ty[i] = b->y;
}

static void take(char kind) {
  int64_t now = W->in.now;
  const char *say = "";
  switch (kind) {
    case 'W': W->wide = WIDE_S; say = "wide"; break;
    case 'S': W->slow = SLOW_S; say = "slow"; break;
    case 'F': W->fire = FIRE_S; say = "fire!"; break;
    case '+': if (W->lives < LIVES_MAX) W->lives++; say = "+1 ball"; break;
    case 'M': {
      say = "more balls";
      ball_t *src = NULL;
      for (int i = 0; i < MAX_BALLS && !src; i++) if (W->balls[i].on) src = &W->balls[i];
      for (int i = 0, k = 0; src && i < MAX_BALLS && k < 2; i++) {
        if (W->balls[i].on) continue;
        W->balls[i] = *src;
        launch(&W->balls[i], k++ ? 0.55f : -0.55f);
      }
      break;
    }
  }
  W->score += 25;
  fx_pop(&W->fx, now, W->px, PADDLE_Y - 24, say);
  ESP_LOGI(TAG, "capsule %c", kind);
}

static void drop(float x, float y) {
  if (esp_random() % 100 >= DROP_PCT) return;
  for (int i = 0; i < MAX_CAPS; i++) {
    if (W->caps[i].on) continue;
    uint32_t r = esp_random() % 100;
    char k = r < 30 ? 'W' : r < 58 ? 'M' : r < 76 ? 'S' : r < 94 ? 'F' : '+';
    W->caps[i] = (cap_t){true, k, x - 5, y};
    return;
  }
}

static void brick_hit(int r, int c) {
  fx_t *fx = &W->fx;
  float x = BRICK_X0 + c * BRICK_DX + BRICK_W / 2.0f, y = BRICK_Y0 + r * BRICK_DY + BRICK_H / 2.0f;
  bool fire = W->fire > 0;
  W->hp[r][c] = fire ? 0 : W->hp[r][c] - 1;
  if (W->hp[r][c]) {  // cracked
    fx_burst(fx, W->in.now, x, y, 3, 45, 200);
    return;
  }
  W->left--;
  W->combo++;
  int mult = 1 + W->combo / 4;
  if (mult > 5) mult = 5;
  W->score += (10 + (ROWS - r) * 2) * mult;
  fx_burst(fx, W->in.now, x, y, 7, 80, 200);
  if (W->combo % 4 == 0 && W->combo <= 16) {
    char s[12];
    snprintf(s, sizeof s, "x%d", mult);
    fx_pop(fx, W->in.now, x, y - 4, s);
  }
  drop(x, y);
}

// Moves one ball by `dt` in small steps, so it can't skip through a brick or the paddle.
static void move_ball(ball_t *b, float dt) {
  int steps = (int)(W->speed * dt / 1.5f) + 1;
  float sdt = dt / steps;
  for (int s = 0; s < steps; s++) {
    float ox = b->x, oy = b->y;
    b->x += b->vx * sdt;
    b->y += b->vy * sdt;
    if (b->x < 0) b->x = 0, b->vx = fabsf(b->vx);
    if (b->x > GFX_W - BALL) b->x = GFX_W - BALL, b->vx = -fabsf(b->vx);
    if (b->y < TOP) b->y = TOP, b->vy = fabsf(b->vy);
    float pl = W->px - W->pw / 2.0f;
    if (b->vy > 0 && oy + BALL <= PADDLE_Y && b->y + BALL >= PADDLE_Y && b->x + BALL > pl - 1 && b->x < pl + W->pw + 1) {
      float off = ((b->x + BALL / 2.0f) - W->px) / (W->pw / 2.0f);
      off = off < -1 ? -1 : off > 1 ? 1 : off;
      W->speed = fminf(SPEED_MAX, W->speed + SPEED_HIT);
      b->vx = W->speed * sinf(off * MAX_ANGLE);
      b->vy = -W->speed * cosf(off * MAX_ANGLE);
      b->y = PADDLE_Y - BALL;
      W->t_flash = W->in.now;
      W->combo = 0;
      for (int i = 0; i < 3; i++) fx_puff(&W->fx, W->in.now, b->x + 2, PADDLE_Y - 1, frand(-45, 45), frand(-40, -10), 200);
    }
    // bricks: one per step; the face it came through decides the bounce
    int c0 = (int)((b->x - BRICK_X0) / BRICK_DX), r0 = (int)((b->y - BRICK_Y0) / BRICK_DY);
    for (int r = r0 - 1; r <= r0 + 1; r++) {
      for (int c = c0 - 1; c <= c0 + 1; c++) {
        if (r < 0 || r >= ROWS || c < 0 || c >= COLS || !W->hp[r][c]) continue;
        float x = BRICK_X0 + c * BRICK_DX, y = BRICK_Y0 + r * BRICK_DY;
        if (b->x + BALL <= x || b->x >= x + BRICK_W || b->y + BALL <= y || b->y >= y + BRICK_H) continue;
        if (W->fire <= 0) {
          if (ox + BALL <= x || ox >= x + BRICK_W) b->vx = -b->vx, b->x = ox;
          else b->vy = -b->vy, b->y = oy;
        }
        brick_hit(r, c);
        r = ROWS + 9;  // done with this step
        break;
      }
    }
  }
}

// ---- drawing

static void draw_brick(int c, int r, int dy) {
  int x = BRICK_X0 + c * BRICK_DX, y = BRICK_Y0 + r * BRICK_DY + dy;
  const char solid = WALLS[(W->level - 1) % N_WALLS][r][c];
  if (solid == '=' && W->hp[r][c] == 2) {  // solid, with rivets
    gfx_fill(x, y, BRICK_W, BRICK_H, 15);
    gfx_fill(x + 2, y + 2, 1, 2, 0), gfx_fill(x + BRICK_W - 3, y + 2, 1, 2, 0);
    return;
  }
  gfx_frame(x, y, BRICK_W, BRICK_H, 15);
  if (solid == '=') {  // cracked
    static const int8_t crack[10] = {1, 1, 2, 2, 3, 3, 2, 3, 4, 4};
    for (int i = 0; i < 10; i++) gfx_pixel(x + 4 + i, y + crack[i], 15);
  } else if (r % 3 == 0) {
    gfx_hline(x + 3, y + 2, BRICK_W - 6, 15);
    gfx_hline(x + 3, y + 3, BRICK_W - 6, 15);
  } else if (r % 3 == 1) {
    for (int i = 3; i < BRICK_W - 2; i += 3) gfx_fill(x + i, y + 2, 1, 2, 15);
  } else {
    game_dither(x + 2, y + 2, BRICK_W - 4, 2, 0);
  }
}

static void draw_paddle(void) {
  int w = (int)lroundf(W->pw), x = (int)lroundf(W->px - w / 2.0f);
  int y = PADDLE_Y + (W->in.now - W->t_flash < 60000 ? 1 : 0);  // it gives a little
  gfx_fill(x + 1, y, w - 2, 1, 15);
  gfx_fill(x, y + 1, w, 2, 15);
  gfx_fill(x + 1, y + 3, w - 2, 1, 15);
  gfx_fill(x + 4, y + 1, 1, 2, 0), gfx_fill(x + w - 5, y + 1, 1, 2, 0);
}

static void draw_ball(const ball_t *b, int64_t now) {
  for (int i = 0; i < TRAIL; i++) {
    if (W->fire > 0) gfx_fill((int)b->tx[i] + 1, (int)b->ty[i] + 1, 2, 2, 15);
    else if (i % 2 == 0) gfx_pixel((int)b->tx[i] + 2, (int)b->ty[i] + 2, 15);
  }
  int x = (int)lroundf(b->x), y = (int)lroundf(b->y);
  gfx_fill(x + 1, y, BALL - 2, BALL, 15);
  gfx_fill(x, y + 1, BALL, BALL - 2, 15);
  if (W->fire > 0 && ((now / 60000) & 1)) {
    gfx_pixel(x - 1, y - 1, 15), gfx_pixel(x + BALL, y - 1, 15), gfx_pixel(x - 1, y + BALL, 15), gfx_pixel(x + BALL, y + BALL, 15);
  }
}

static void draw(state_t st, bool new_best, int64_t now) {
  gfx_clear();
  float t = (now - W->t_wall) / 450000.0f;  // a new wall drops into place, row after row
  for (int r = 0; r < ROWS; r++) {
    float u = t * 1.6f - (ROWS - 1 - r) * 0.12f;
    u = u < 0 ? 0 : u > 1 ? 1 : u;
    int dy = st == READY ? 0 : (int)(-70 * (1 - u) * (1 - u));
    for (int c = 0; c < COLS; c++) {
      if (W->hp[r][c]) draw_brick(c, r, dy);
    }
  }
  for (int i = 0; i < MAX_CAPS; i++) {
    if (W->caps[i].on) game_capsule((int)W->caps[i].x, (int)W->caps[i].y, W->caps[i].kind);
  }
  draw_paddle();
  if (st == SERVE || st == PLAY) {
    for (int i = 0; i < MAX_BALLS; i++) {
      if (W->balls[i].on) draw_ball(&W->balls[i], now);
    }
  }
  fx_draw(&W->fx, now);
  char s[24];
  if (st != READY) {
    gfx_fill(0, 0, GFX_W, TOP - 1, 0);
    for (int x = 0; x < GFX_W; x += 3) gfx_pixel(x, TOP - 1, 15);
    snprintf(s, sizeof s, "%d", W->score);
    gfx_text(&font_small, GFX_W - 3, 0, s, 15, GFX_RIGHT);
    for (int i = 0; i < W->lives; i++) gfx_fill(3 + i * 6, 5, 4, 4, 15);
    // what is running, and for how long
    float left = fmaxf(W->fire / FIRE_S, fmaxf(W->wide / WIDE_S, W->slow / SLOW_S));
    if (left > 0) {
      gfx_fill(GFX_W / 2 - 15, 6, (int)(30 * left) + 1, 2, 15);
    } else {
      snprintf(s, sizeof s, "level %d", W->level);
      gfx_text(&font_small, GFX_W / 2, 0, s, 15, GFX_CENTER);
    }
  }
  if (st == READY) {
    game_card(66, 50);
    gfx_text(&font_medium, GFX_W / 2, 66, "Bounce Ball", 15, GFX_CENTER);
    gfx_text(&font_small, GFX_W / 2, 84, "tap to start, slide to move", 15, GFX_CENTER);
    snprintf(s, sizeof s, "best %d", s_best);
    gfx_text(&font_small, GFX_W / 2, 95, s, 15, GFX_CENTER);
  } else if (st == SERVE && now - W->t_serve < SERVE_US - 200000 && W->left && now - W->t_wall < SERVE_US) {
    snprintf(s, sizeof s, "Level %d", W->level);
    gfx_text(&font_medium, GFX_W / 2, 80, s, 15, GFX_CENTER);
  } else if (st == OVER) {
    game_card(TOP + 4, 100);
    gfx_text(&font_medium, GFX_W / 2, 26, new_best ? "New best!" : "Game over", 15, GFX_CENTER);
    snprintf(s, sizeof s, "%d", W->score);
    gfx_text(&font_medium, GFX_W / 2, 48, s, 15, GFX_CENTER);
    gfx_text(&font_small, GFX_W / 2, 76, "tap to play again", 15, GFX_CENTER);
    gfx_text(&font_small, GFX_W / 2, 88, "hold the middle to leave", 15, GFX_CENTER);
  }
}

// ---- the game

static state_t step(state_t st) {
  const gin_t *in = &W->in;
  int64_t now = in->now;
  float dt = in->dt;
  // the paddle: narrower with the levels, wide with a W; it follows the finger closely
  float want = fmaxf(20, 31 - 1.2f * (W->level - 1)) * (W->wide > 0 ? 1.55f : 1.0f);
  W->pw += (want - W->pw) * (1.0f - expf(-dt * 12.0f));
  if (in->finger >= 0) W->px += (in->finger * GFX_W - W->px) * (1.0f - expf(-dt * 30.0f));
  W->px = fmaxf(W->pw / 2, fminf(GFX_W - W->pw / 2, W->px));
  if (W->wide > 0) W->wide -= dt;
  if (W->slow > 0) W->slow -= dt;
  if (W->fire > 0) W->fire -= dt;

  if (st == SERVE) {
    ball_t *b = &W->balls[0];
    b->x = W->px - BALL / 2.0f;
    b->y = PADDLE_Y - BALL;
    if (now - W->t_serve > SERVE_US) {
      W->speed = level_speed();
      launch(b, frand(-0.4f, 0.4f));
      return PLAY;
    }
    return SERVE;
  }
  float pace = W->slow > 0 ? 0.62f : 1.0f;
  W->t_trail -= dt;
  bool mark = W->t_trail <= 0;
  if (mark) W->t_trail = 0.035f;
  int alive = 0;
  for (int i = 0; i < MAX_BALLS; i++) {
    ball_t *b = &W->balls[i];
    if (!b->on) continue;
    if (mark) {
      memmove(b->tx + 1, b->tx, sizeof(float) * (TRAIL - 1));
      memmove(b->ty + 1, b->ty, sizeof(float) * (TRAIL - 1));
      b->tx[0] = b->x, b->ty[0] = b->y;
    }
    move_ball(b, dt * pace);
    if (b->y > GFX_H) b->on = false;
    else alive++;
  }
  for (int i = 0; i < MAX_CAPS; i++) {
    cap_t *c = &W->caps[i];
    if (!c->on) continue;
    c->y += 38.0f * dt;
    if (c->y + 11 >= PADDLE_Y && c->y < PADDLE_Y + 4 && c->x + 11 > W->px - W->pw / 2 && c->x < W->px + W->pw / 2) {
      c->on = false;
      take(c->kind);
      if (c->kind == 'M') alive = MAX_BALLS;
    } else if (c->y > GFX_H) {
      c->on = false;
    }
  }
  if (W->left == 0) {  // the wall is down: the next one
    W->score += 50 * W->level;
    W->level++;
    build_wall();
    serve();
    ESP_LOGI(TAG, "level %d", W->level);
    return SERVE;
  }
  if (!alive) {
    fx_shake(&W->fx, now, 250);
    if (--W->lives <= 0) return OVER;
    serve();
    return SERVE;
  }
  return PLAY;
}

void game_ball(QueueHandle_t q, uint8_t *fb, void (*show)(const uint8_t *fb)) {
  game_ball_best();
  W = heap_caps_calloc(1, sizeof *W, MALLOC_CAP_SPIRAM);
  if (!W) return;
  gin_init(&W->in);
  W->level = 5;  // a pretty one behind the start screen
  W->px = GFX_W / 2.0f, W->pw = 31;
  build_wall();
  state_t st = READY;
  bool new_best = false;
  int64_t t_over = 0;
  ESP_LOGI(TAG, "Bounce Ball");
  while (gin_step(&W->in, q, st == READY || st == OVER)) {
    if ((st == READY && W->in.tap) || (st == OVER && gin_again(&W->in, t_over))) {
      W->level = 1, W->lives = LIVES, W->score = 0, new_best = false;
      build_wall();
      serve();
      st = SERVE;
    } else if (st == SERVE || st == PLAY) {
      st = step(st);
      if (st == OVER) {
        t_over = W->in.now;
        gin_over(&W->in);
        if (W->score > s_best) {
          game_save_best("ball_best", &s_best, W->score);
          new_best = true;
        }
        ESP_LOGI(TAG, "over at %d, level %d (best %d)", W->score, W->level, s_best);
      }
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
