// Bubble Pop (games.h): slide along the strip to aim, lift the finger to shoot. Three or more of
// a kind that touch pop, and whatever hung on them falls for double points. Five shots that pop
// nothing push a new row in from the top (fewer on later levels); a bubble past the dashed line
// ends the game. Dropping six or more at once earns a bomb. The panel has no colours, so the
// kinds are patterns. The dotted line shows the whole way, walls included: it runs the same code
// as the shot.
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

static const char *TAG = "bubble";

#define TOP 13            // the field starts under the score line
#define D 14              // px between neighbours in a row
#define ROW_H 12
#define COLS 11           // a shifted row holds one less
#define ROWS 10           // stored; row LOSE_ROW ends the game
#define LOSE_ROW 7
#define X0 10             // centre of the first bubble
#define Y0 (TOP + 8)
#define LINE_Y (TOP + 1 + LOSE_ROW * ROW_H + 2)
#define GUN_X (GFX_W / 2)
#define GUN_Y 119
#define ANGLE_MAX 1.22f   // rad from straight up at the ends of the strip
#define FLY 300.0f        // px/s
#define HIT 12.0f         // px between centres that count as touching, so it slips through gaps
#define KINDS 5
#define BOMB 6
#define BOMB_R 30
#define MAX_FALL 40
#define PUSH_US 260000
#define LIFT_US 70000     // a lifting finger smears its place: aim as it was this long ago
#define HIST 12
#define AWAY_US 120000000LL

typedef struct { float x, y, vx, vy; } shot_t;
typedef struct { bool on; uint8_t kind; float x, y, vx, vy; } fall_t;
typedef struct {
  fx_t fx;
  gin_t in;
  uint8_t cell[ROWS][COLS];  // 0 none, 1..KINDS
  fall_t fall[MAX_FALL];
  struct { int64_t t; float a; } hist[HIST];
  int hist_n;
  shot_t shot;
  float aim;
  int shift;                 // 1: the even rows are the shifted ones
  int level, score, misses, allowed, shots;
  uint8_t gun, next;
  bool armed;
  int64_t t_push, t_level;
} world_t;
static world_t *W;

static int s_best = -1;
int game_bubble_best(void) { return game_best("bubble_best", &s_best); }

typedef enum { READY, AIM, FLYING, OVER } state_t;

// ---- the field

static bool shifted(int r) { return ((r + W->shift) & 1) != 0; }
static int cols(int r) { return COLS - shifted(r); }
static float cx(int r, int c) { return X0 + c * D + (shifted(r) ? D / 2 : 0); }
static float cy(int r) { return Y0 + r * ROW_H; }
static float dist2(float x, float y, int r, int c) {
  float dx = cx(r, c) - x, dy = cy(r) - y;
  return dx * dx + dy * dy;
}

// Marks what hangs together with (r, c): the same kind only, or anything.
static int flood(int r, int c, bool same, bool seen[ROWS][COLS]) {
  uint8_t st[ROWS * COLS][2];
  int n = 0, count = 0;
  seen[r][c] = true;
  st[n][0] = r, st[n++][1] = c;
  while (n) {
    n--;
    int y = st[n][0], x = st[n][1];
    count++;
    for (int i = y - 1; i <= y + 1; i++) {
      for (int j = x - 1; j <= x + 1; j++) {
        if (i < 0 || i >= ROWS || j < 0 || j >= cols(i) || seen[i][j] || !W->cell[i][j]) continue;
        if (same && W->cell[i][j] != W->cell[y][x]) continue;
        if (dist2(cx(y, x), cy(y), i, j) > (D + 2) * (D + 2)) continue;
        seen[i][j] = true;
        st[n][0] = i, st[n++][1] = j;
      }
    }
  }
  return count;
}

static int lowest(void) {
  for (int r = ROWS - 1; r >= 0; r--) {
    for (int c = 0; c < COLS; c++) if (W->cell[r][c]) return r;
  }
  return -1;
}

static int kinds_now(void) { return W->level < 2 ? 3 : W->level < 4 ? 4 : KINDS; }

// Only kinds that are still up: every shot can count.
static uint8_t deal(void) {
  int n[KINDS + 1] = {0}, all = 0;
  for (int r = 0; r < ROWS; r++) {
    for (int c = 0; c < COLS; c++) if (W->cell[r][c]) n[W->cell[r][c]] = 1;
  }
  for (int k = 1; k <= KINDS; k++) all += n[k];
  if (!all) return 1 + esp_random() % kinds_now();
  int pick = esp_random() % all;
  for (int k = 1; k <= KINDS; k++) if (n[k] && pick-- == 0) return k;
  return 1;
}

static void fill_row(int r) {
  for (int c = 0; c < cols(r); c++) {
    // runs of a kind, so there is something to go for
    bool follow = esp_random() % 100 < 42;
    uint8_t k = c && follow ? W->cell[r][c - 1] : 0;
    W->cell[r][c] = k ? k : 1 + esp_random() % kinds_now();
  }
}

static void new_level(void) {
  memset(W->cell, 0, sizeof W->cell);
  W->shift = 0;
  int rows = 3 + W->level / 2;
  if (rows > 5) rows = 5;
  for (int r = 0; r < rows; r++) fill_row(r);
  W->allowed = W->level < 3 ? 5 : W->level < 6 ? 4 : 3;
  W->misses = 0;
  W->gun = deal(), W->next = deal();
  W->t_level = W->t_push = W->in.now;
}

static void push_row(void) {
  memmove(W->cell[1], W->cell[0], sizeof W->cell - sizeof W->cell[0]);
  memset(W->cell[0], 0, sizeof W->cell[0]);
  W->shift ^= 1;
  fill_row(0);
  W->t_push = W->in.now;
}

// ---- the shot

static shot_t aimed(float a) { return (shot_t){GUN_X, GUN_Y, sinf(a), -cosf(a)}; }

// Moves it on by `px`; true when it touches a bubble or the ceiling.
static bool fly(shot_t *s, float px) {
  while (px > 0) {
    float d = px < 1.5f ? px : 1.5f;
    px -= d;
    s->x += s->vx * d, s->y += s->vy * d;
    if (s->x < X0) s->x = 2 * X0 - s->x, s->vx = -s->vx;
    const float right = X0 + (COLS - 1) * D;
    if (s->x > right) s->x = 2 * right - s->x, s->vx = -s->vx;
    if (s->y <= Y0) return true;
    int r0 = (int)((s->y - Y0) / ROW_H);
    for (int r = r0 - 1; r <= r0 + 2; r++) {
      if (r < 0 || r >= ROWS) continue;
      for (int c = 0; c < cols(r); c++) if (W->cell[r][c] && dist2(s->x, s->y, r, c) < HIT * HIT) return true;
    }
  }
  return false;
}

// The free place nearest to where it stopped, next to a bubble or the ceiling.
static bool place(const shot_t *s, int *pr, int *pc) {
  float best = 1e9f;
  for (int r = 0; r < ROWS; r++) {
    for (int c = 0; c < cols(r); c++) {
      if (W->cell[r][c]) continue;
      float d = dist2(s->x, s->y, r, c);
      if (d >= best) continue;
      bool held = r == 0;
      for (int i = r - 1; i <= r + 1 && !held; i++) {
        for (int j = c - 1; j <= c + 1 && !held; j++) {
          if (i < 0 || i >= ROWS || j < 0 || j >= cols(i) || !W->cell[i][j]) continue;
          held = dist2(cx(r, c), cy(r), i, j) <= (D + 2) * (D + 2);
        }
      }
      if (held) best = d, *pr = r, *pc = c;
    }
  }
  return best < 1e9f;
}

static void let_fall(int r, int c, bool pop) {
  uint8_t k = W->cell[r][c];
  W->cell[r][c] = 0;
  if (pop) {
    fx_burst(&W->fx, W->in.now, cx(r, c), cy(r), 5, 75, 120);
    return;
  }
  for (int i = 0; i < MAX_FALL; i++) {
    if (W->fall[i].on) continue;
    W->fall[i] = (fall_t){true, k, cx(r, c), cy(r), frand(-28, 28), frand(-50, 0)};
    return;
  }
}

// The shot has stopped: pop, drop, score. Returns the state that follows.
static state_t land(void) {
  int64_t now = W->in.now;
  int r = 0, c = 0, popped = 0, dropped = 0;
  bool bomb = W->gun == BOMB;
  W->shots++;
  if (!place(&W->shot, &r, &c)) return OVER;
  if (bomb) {
    float x = cx(r, c), y = cy(r);
    for (int i = 0; i < ROWS; i++) {
      for (int j = 0; j < cols(i); j++) if (W->cell[i][j] && dist2(x, y, i, j) <= BOMB_R * BOMB_R) let_fall(i, j, true), popped++;
    }
    fx_burst(&W->fx, now, x, y, 14, 130, 0);
    fx_shake(&W->fx, now, 220);
  } else {
    W->cell[r][c] = W->gun;
    bool seen[ROWS][COLS] = {0};
    if (flood(r, c, true, seen) >= 3) {
      for (int i = 0; i < ROWS; i++) for (int j = 0; j < COLS; j++) if (seen[i][j]) let_fall(i, j, true), popped++;
    }
  }
  if (popped) {  // what no longer hangs from the ceiling
    bool held[ROWS][COLS] = {0};
    for (int j = 0; j < cols(0); j++) if (W->cell[0][j] && !held[0][j]) flood(0, j, false, held);
    for (int i = 0; i < ROWS; i++) for (int j = 0; j < COLS; j++) if (W->cell[i][j] && !held[i][j]) let_fall(i, j, false), dropped++;
    int pts = popped * 10 + dropped * 20;
    W->score += pts;
    char s[12];
    snprintf(s, sizeof s, "+%d", pts);
    fx_pop(&W->fx, now, cx(r, c), cy(r) - 8, s);
  }
  W->gun = W->next;
  if (lowest() < 0) {
    W->score += 100 * W->level;
    W->level++;
    new_level();
    ESP_LOGI(TAG, "level %d", W->level);
    return AIM;
  }
  W->next = dropped >= 6 ? BOMB : deal();
  if (W->gun != BOMB) {  // its kind may just have gone
    bool up = false;
    for (int i = 0; i < ROWS && !up; i++) for (int j = 0; j < COLS; j++) if (W->cell[i][j] == W->gun) up = true;
    if (!up) W->gun = deal();
  }
  if (!popped && ++W->misses >= W->allowed) W->misses = 0, push_row();
  return lowest() >= LOSE_ROW ? OVER : AIM;
}

// ---- drawing

static void draw_bubble(int x, int y, int kind) {  // 13 x 13 round x, y
  static uint16_t art[BOMB + 1][13];
  if (!art[1][0]) {
    for (int k = 1; k <= BOMB; k++) {
      for (int j = -6; j <= 6; j++) {
        uint16_t bits = 0;
        for (int i = -6; i <= 6; i++) {
          int d = i * i + j * j;
          if (d > 42) continue;
          bool on = d > 29;
          if (k == 1) on = !((i == -3 && (j == -2 || j == -1)) || (j == -3 && (i == -2 || i == -1)));  // full, a glint
          if (k == 3 && d <= 6) on = true;                    // a dot
          if (k == 4 && (i + 6) % 3 == 0) on = true;          // stripes
          if (k == 5 && j > 0) on = true;                     // half full
          if (k == BOMB) on = !(d <= 16 && (i == 0 || j == 0 || i == j || i == -j));  // a star
          if (on) bits |= 1u << (i + 6);
        }
        art[k][j + 6] = bits;
      }
    }
  }
  for (int j = 0; j < 13; j++) {
    for (int i = 0; i < 13; i++) if (art[kind][j] >> i & 1) gfx_pixel(x - 6 + i, y - 6 + j, 15);
  }
}

static void draw_aim(int64_t now) {
  shot_t s = aimed(W->aim);
  fly(&s, 11);
  int phase = (int)(now / 60000) % 6;  // the dots run along
  for (int i = 0; i < 400; i++) {
    if (fly(&s, 1)) break;
    if (i % 6 == phase) gfx_pixel((int)lroundf(s.x), (int)lroundf(s.y), 15);
  }
  int r, c;
  if (W->gun != BOMB && place(&s, &r, &c)) {  // where it will sit
    int x = (int)cx(r, c), y = (int)cy(r);
    for (int k = 0; k < 12; k++) gfx_pixel(x + (int)lroundf(6 * cosf(k * 0.5236f)), y + (int)lroundf(6 * sinf(k * 0.5236f)), 15);
  }
}

static void draw(state_t st, bool new_best, int64_t now) {
  gfx_clear();
  float u = (now - W->t_push) / (float)PUSH_US;
  int dy = st == READY || u >= 1 ? 0 : (int)(-ROW_H * (1 - u) * (1 - u));
  for (int r = 0; r < ROWS; r++) {
    for (int c = 0; c < cols(r); c++) if (W->cell[r][c]) draw_bubble((int)cx(r, c), (int)cy(r) + dy, W->cell[r][c]);
  }
  for (int i = 0; i < MAX_FALL; i++) if (W->fall[i].on) draw_bubble((int)W->fall[i].x, (int)W->fall[i].y, W->fall[i].kind);
  char s[24];
  if (st == AIM || st == FLYING) {
    bool close = lowest() >= LOSE_ROW - 1 && ((now / 200000) & 1);
    for (int x = 0; x < GFX_W; x += close ? 4 : 8) gfx_hline(x, LINE_Y, 3, 15);
    if (st == AIM) draw_aim(now);
    if (st == AIM) draw_bubble(GUN_X, GUN_Y, W->gun);
    else draw_bubble((int)lroundf(W->shot.x), (int)lroundf(W->shot.y), W->gun);
    draw_bubble(34, GUN_Y, W->next);
    gfx_text(&font_small, 2, GUN_Y - 8, "next", 15, GFX_LEFT);
    for (int i = 0; i < W->allowed; i++) {  // misses left before a new row
      int x = GFX_W - 6 - i * 7;
      if (i < W->allowed - W->misses) gfx_fill(x, GUN_Y - 2, 4, 4, 15);
      else gfx_pixel(x + 1, GUN_Y, 15);
    }
  }
  fx_draw(&W->fx, now);
  if (st != READY) {
    gfx_fill(0, 0, GFX_W, TOP - 1, 0);
    for (int x = 0; x < GFX_W; x += 3) gfx_pixel(x, TOP - 1, 15);
    snprintf(s, sizeof s, "%d", W->score);
    gfx_text(&font_small, 2, 0, s, 15, GFX_LEFT);
    snprintf(s, sizeof s, "level %d", W->level);
    gfx_text(&font_small, GFX_W - 2, 0, s, 15, GFX_RIGHT);
  }
  if (st == READY) {
    game_card(56, 66);
    gfx_text(&font_medium, GFX_W / 2, 58, "Bubble Pop", 15, GFX_CENTER);
    gfx_text(&font_small, GFX_W / 2, 78, "slide to aim, lift to shoot", 15, GFX_CENTER);
    gfx_text(&font_small, GFX_W / 2, 89, "three of a kind pop", 15, GFX_CENTER);
    snprintf(s, sizeof s, "best %d", s_best);
    gfx_text(&font_small, GFX_W / 2, 102, s, 15, GFX_CENTER);
  } else if (st == OVER) {
    game_card(TOP + 4, 100);
    gfx_text(&font_medium, GFX_W / 2, 26, new_best ? "New best!" : "Game over", 15, GFX_CENTER);
    snprintf(s, sizeof s, "%d", W->score);
    gfx_text(&font_medium, GFX_W / 2, 48, s, 15, GFX_CENTER);
    gfx_text(&font_small, GFX_W / 2, 76, "tap to play again", 15, GFX_CENTER);
    gfx_text(&font_small, GFX_W / 2, 88, "hold the middle to leave", 15, GFX_CENTER);
  } else if (W->level > 1 && now - W->t_level < 1100000) {
    game_card(78, 20);
    snprintf(s, sizeof s, "Level %d", W->level);
    gfx_text(&font_medium, GFX_W / 2, 80, s, 15, GFX_CENTER);
  }
}

// ---- the game

// Follows the finger; true when it lifts and the shot goes.
static bool aim(void) {
  const gin_t *in = &W->in;
  if (in->finger >= 0) {
    float want = (in->finger * 2 - 1) * ANGLE_MAX;
    if (in->press || !W->armed) W->hist_n = 0;
    if (in->press) W->aim = want;  // straight to a new touch, smoothly after it
    else W->aim += (want - W->aim) * (1.0f - expf(-in->dt * 20.0f));
    W->hist[W->hist_n++ % HIST] = (typeof(W->hist[0])){in->now, W->aim};
    W->armed = true;
    return false;
  }
  if (!W->armed) return false;
  W->armed = false;
  for (int i = 1; i <= W->hist_n && i <= HIST; i++) {
    W->aim = W->hist[(W->hist_n - i) % HIST].a;
    if (in->now - W->hist[(W->hist_n - i) % HIST].t >= LIFT_US) break;
  }
  return true;
}

static state_t step(state_t st) {
  if (st == AIM) {
    if (!aim()) return AIM;
    W->shot = aimed(W->aim);
    return FLYING;
  }
  return fly(&W->shot, FLY * W->in.dt) ? land() : FLYING;
}

static bool save(void) {
  bool best = W->score > s_best;
  if (best) game_save_best("bubble_best", &s_best, W->score);
  ESP_LOGI(TAG, "over at %d, level %d, %d shots (best %d)", W->score, W->level, W->shots, s_best);
  return best;
}

void game_bubble(QueueHandle_t q, uint8_t *fb, void (*show)(const uint8_t *fb)) {
  game_bubble_best();
  W = heap_caps_calloc(1, sizeof *W, MALLOC_CAP_SPIRAM);
  if (!W) return;
  gin_init(&W->in);
  W->level = 4;  // all the kinds behind the start screen
  new_level();
  state_t st = READY;
  bool new_best = false;
  int64_t t_over = 0;
  ESP_LOGI(TAG, "Bubble Pop");
  while (gin_step(&W->in, q, st == READY || st == OVER)) {
    int64_t now = W->in.now;
    if ((st == READY && W->in.tap) || (st == OVER && gin_again(&W->in, t_over))) {
      W->level = 1, W->score = W->shots = 0, W->aim = 0, W->armed = new_best = false;
      memset(W->fall, 0, sizeof W->fall);
      new_level();
      st = AIM;
    } else if (st == AIM || st == FLYING) {
      st = step(st);
      if (st == OVER) {
        t_over = now;
        gin_over(&W->in);
        fx_shake(&W->fx, now, 300);
        new_best = save();
      } else if (now - W->in.t_input > AWAY_US) {  // nothing here ends a round nobody plays
        save();
        break;
      }
    }
    for (int i = 0; i < MAX_FALL; i++) {
      fall_t *f = &W->fall[i];
      if (!f->on) continue;
      f->vy += 420 * W->in.dt;
      f->x += f->vx * W->in.dt, f->y += f->vy * W->in.dt;
      if (f->y > GFX_H + 7) f->on = false;
    }
    fx_step(&W->fx, now, W->in.dt);
    gfx_bind(fb);
    draw(st, new_best, now);
    fx_shake_frame(&W->fx, now, fb);
    show(fb);
    vTaskDelay(pdMS_TO_TICKS(12));
  }
  ESP_LOGI(TAG, "left, best %d", s_best);
  free(W);
  W = NULL;
}
