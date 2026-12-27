// Host: plays a game with a bot in simulated time, to check it is fair and to render frames.
//   gcc -DGAME_FILE='"run.c"' -DGAME=1..4 ...; games_host SEED RUNS NOISE_MS [OUT.raw EVERY MAXFRAMES]
// NOISE_MS: how far the bot's timing and aim are off (0 = plays perfectly).
// Prints each run's length and score. OUT.raw: framebuffers (gfx.h layout) back to back, and OUT.raw.touch: the
// finger at each of them (raw strip position, 0 = lifted). SLING_CP="6 0": the fort and score Robo Sling starts at.
#include <stdbool.h>
#include <stdint.h>
int g_log = 0;
#include GAME_FILE
#include "touch.h"

#define FRAME_US 28000
#define OVER_STATE (GAME == 1 || GAME == 7 ? 2 : 3)
static int64_t T = 1000000;
static uint32_t rng = 1;
static bool t_down, ev_ready;
static uint8_t t_pos = 0x78;
static uint32_t t_presses;
static touch_event_t ev;
static int runs, runs_max, noise_ms, last_score;
static double noise;
static int64_t t_start, down_since;
static FILE *out, *out_t;
static int every = 1, frames, saved, max_frames = 1 << 30;

int64_t esp_timer_get_time(void) { return T; }
uint32_t esp_random(void) { rng ^= rng << 13, rng ^= rng >> 17, rng ^= rng << 5; return rng * 2685821657u; }
bool touch_down(void) { return t_down; }
uint32_t touch_presses(void) { return t_presses; }
void touch_last(uint8_t *p, uint8_t *f) { *p = t_pos, *f = t_down ? 0x80 : 0; }
int xQueueReceive(QueueHandle_t q, void *e, int w) {
  (void)q, (void)w;
  if (!ev_ready) return 0;
  *(touch_event_t *)e = ev, ev_ready = false;
  return 1;
}
void xQueueReset(QueueHandle_t q) { (void)q; ev_ready = false; }
int settings_get_str(const char *k, char *b, size_t n) {
  const char *cp = getenv("SLING_CP");
  if (!cp || strcmp(k, "sling_cp")) return 1;
  snprintf(b, n, "%s", cp);
  return 0;
}
int settings_set_str(const char *k, const char *v) { (void)k; last_score = atoi(v); return 0; }
bool ui_updating(void) { return runs >= runs_max || saved >= max_frames; }

static uint32_t brng = 7;
static double jit(void) { brng = brng * 1103515245u + 12345u; return ((brng >> 8) % 2001 / 1000.0 - 1.0) * noise; }
static void press(void) { if (!t_down) t_down = true, t_presses++, down_since = T; }
static void release(void) { if (t_down) t_down = false, ev = (touch_event_t){.kind = TOUCH_TAP, .zone = 1}, ev_ready = true; }
static void point(double u) { u = u < 0 ? 0 : u > 1 ? 1 : u; t_pos = (uint8_t)(0xE1 - u * (0xE1 - 9)); press(); }

#if GAME == 1  // Robo Run
static double aim = 0;
static void bot(void) {
  if (t_down) { if (T - down_since > 380000) release(); return; }
  if (W->y > 0 || W->falling) return;
  for (int i = 0; i < MAX_OBST; i++) {
    obst_t *o = &W->ob[i];
    if (!o->on || o->kind == O_DRONE) continue;
    int x, y, w, h;
    obst_box(o, &x, &y, &w, &h);
    double d = x + w / 2.0 - (ROBOT_X + 6.5);
    if (d < 0) continue;
    double t = d / W->speed;
    if (t <= 0.267 + aim) { press(); aim = jit(); return; }
  }
}
static int score(void) { return W->score; }
#elif GAME == 2  // Bounce Ball
static double aim = 0; static int64_t t_aim;
static void bot(void) {
  if (T > t_aim) aim = jit() * 120 + ((esp_random() % 100) / 50.0 - 1) * W->pw * 0.3, t_aim = T + 700000;
  double bx = W->px, by = -1;
  for (int i = 0; i < MAX_BALLS; i++) if (W->balls[i].on && W->balls[i].vy > 0 && W->balls[i].y > by) by = W->balls[i].y, bx = W->balls[i].x;
  if (by < 60) for (int i = 0; i < MAX_CAPS; i++) if (W->caps[i].on) bx = W->caps[i].x + 5;
  point((bx + aim) / GFX_W);
}
static int score(void) { return W->score; }
#elif GAME == 3  // Highway: picks the lane that stays free longest, looks again every so often
static int64_t t_look;
static void bot(void) {
  if (T < t_look) return;
  t_look = T + 90000 + (int64_t)(fabs(jit()) * 1e6);
  int best = my_lane(), mine = best; double bv = -1e9;
  for (int l = 0; l < LANES; l++) {
    double v = 200;
    int a = l < mine ? l : mine, b = l < mine ? mine : l;
    for (int i = 0; i < MAX_CARS; i++) {
      car_t *c = &W->cars[i]; double h = c->truck ? TRUCK_H : CAR_H;
      if (!c->on || c->y > PLAYER_Y + CAR_H) continue;
      double d = PLAYER_Y - (c->y + h);
      for (int k = a; k <= b; k++) if (c->lane == k || c->to == k) {
        if (k == l && d < v) v = d;
        if (k != mine && d < 12) v = -500;
      }
    }
    for (int i = 0; i < MAX_ITEMS; i++) if (W->items[i].on && W->items[i].lane == l && W->items[i].y < PLAYER_Y) v += 6;
    v -= 8 * abs(l - mine);
    if (v > bv) bv = v, best = l;
  }
  point((best + 0.5) / LANES);
}
static int score(void) { return W->score; }
#elif GAME == 5  // Bubble Pop: tries every aim, takes the one that pops or gathers most
static int64_t t_next; static double best_u;
static double worth(double u) {
  shot_t s = aimed((u * 2 - 1) * ANGLE_MAX); int r, c;
  while (!fly(&s, 1)) {}
  if (!place(&s, &r, &c)) return -99;
  if (W->gun == BOMB) return -r;
  uint8_t keep[ROWS][COLS]; memcpy(keep, W->cell, sizeof keep);
  W->cell[r][c] = W->gun; bool seen[ROWS][COLS] = {0}, held[ROWS][COLS] = {0}; int n = flood(r, c, true, seen), left = 0, was = 0;
  if (n >= 3) {
    for (int i = 0; i < ROWS; i++) for (int j = 0; j < COLS; j++) { was += W->cell[i][j] != 0; if (seen[i][j]) W->cell[i][j] = 0; }
    for (int j = 0; j < cols(0); j++) if (W->cell[0][j] && !held[0][j]) left += flood(0, j, false, held);
  }
  memcpy(W->cell, keep, sizeof keep);
  return n >= 3 ? 20 + was - left : 4 * n - 2 * r;
}
static void bot(void) {
  if (g_state != 1) return;
  for (int r = 0; r < ROWS; r++) for (int c = cols(r); c < COLS; c++) if (W->cell[r][c]) printf("BAD CELL\n"), exit(1);
  if (t_down) { if (T - down_since > 300000) release(), t_next = T + 400000; return; }
  if (T < t_next) return;
  double bv = -1e9;
  for (int i = 4; i <= 212; i++) { double v = worth(i / 216.0) + (esp_random() % 100) / 200.0; if (v > bv) bv = v, best_u = i / 216.0; }
  point(best_u + jit() * 0.4);
}
static int score(void) { return W->score; }
#elif GAME == 6  // Robo Sling; NOISE_MS -1 checks every fort, -2 measures how hard they are
#include "sling_bot.h"
static int score(void) { return W->score; }
#elif GAME == 7  // Star Guard: shoots at what comes down, steps aside from what is close
static double ship = 0.5;
static void bot(void) {
  double x = ship * GFX_W, want = x, bv = -1e9;
  for (int i = 0; i < MAX_ROCKS; i++) {
    rock_t *o = &g_w->rocks[i];
    if (!o->on || o->y > SHIP_Y) continue;
    double t = (SHIP_Y - o->y) / SHOT_V, at = o->x + o->vx * t, v = o->y - fabs(at - x) * 0.6;
    if (v > bv && at > 4 && at < GFX_W - 4) bv = v, want = at;
  }
  for (int i = 0; i < MAX_ROCKS; i++) {
    rock_t *o = &g_w->rocks[i]; double near = ROCK_R[o->size] + 12;
    if (o->on && o->y > SHIP_Y - 30 && fabs(o->x - x) < near) want = o->x + (o->x < GFX_W / 2 ? near + 4 : -near - 4);
  }
  double d = want - x + jit() * 60;
  ship += (d > 5 ? 5 : d < -5 ? -5 : d) / GFX_W;
  ship = ship < 0.03 ? 0.03 : ship > 0.97 ? 0.97 : ship;
  point(ship);
}
static int score(void) { return g_score; }
#else  // Sky Hop
// SKY_GAP: least ms between two taps (the strip and a finger manage about 400); SKY_LAG: ms from
// seeing it to touching.
static double aim = 0;
static int64_t t_go;
static void bot(void) {
  static int gap = -1, lag;
  if (gap < 0) gap = getenv("SKY_GAP") ? atoi(getenv("SKY_GAP")) : 0, lag = getenv("SKY_LAG") ? atoi(getenv("SKY_LAG")) : 0;
  if (t_down) { if (T - down_since > 60000) release(); return; }
  if (t_go) { if (T >= t_go) press(), t_go = 0; return; }
  if (T - down_since < gap * 1000LL) return;
  double ahead = lag / 1000.0;
  double target = 66, bx = 1e9;
  for (int i = 0; i < MAX_TOWERS; i++) {
    tower_t *t = &W->towers[i];
    if (t->on && t->x + CAP_W > DRONE_X && t->x < bx) bx = t->x, target = t->gap_y + t->gap_h / 2.0;
  }
  double vy = W->vy + GRAVITY * ahead, y = W->y + W->vy * ahead + GRAVITY * ahead * ahead / 2;
  if (vy > -20 && y + 3.5 > target + 7 + aim) t_go = T + lag * 1000LL + (int64_t)(jit() * 1e6), aim = jit() * 80;
}
static int score(void) { return W->score; }
#endif

void vTaskDelay(int ms) { (void)ms; T += FRAME_US; }
static uint8_t fb[GFX_BYTES];
static void show(const uint8_t *f) {
  if (out && frames++ % every == 0 && saved < max_frames) fwrite(f, 1, GFX_BYTES, out), fputc(t_down ? t_pos : 0, out_t), saved++;
  // the state machine is private to the game; g_state is set by a hook on its draw()
  extern int g_state;
  static int prev = 0; static int64_t t_state; static int lastsc;
  if (g_state != prev) {
    if (g_state == OVER_STATE) {
      printf("run %d: %.0f s, score %d\n", runs, (T - t_start) / 1e6, lastsc);
      runs++;
    }
    if (prev == 0 || prev == OVER_STATE) t_start = T;
    prev = g_state, t_state = T;
  }
  bool rest = g_state == 0 || g_state == OVER_STATE;
  if (rest) {
    if (T - t_state > 1500000) { if (t_down) release(); else if (!ev_ready) press(); }
    else if (t_down) release(), ev_ready = false;
  } else { lastsc = score(); bot(); if (T - t_start > 600000000LL) { printf("run %d: 600 s still going, score %d\n", runs, lastsc); runs = runs_max; } }
}
int main(int c, char **v) {
  rng = (uint32_t)atoi(v[1]) * 7919 + 1, brng = rng, runs_max = atoi(v[2]), noise_ms = atoi(v[3]), noise = noise_ms / 1000.0;
#if GAME == 6
  if (noise_ms == -2) return spread(), 0;
  if (noise_ms < 0) return check();
#endif
  if (c > 4) out = fopen(v[4], "wb"), every = atoi(v[5]), max_frames = atoi(v[6]);
  if (out) {
    char p[300];
    snprintf(p, sizeof p, "%s.touch", v[4]);
    out_t = fopen(p, "wb");
  }
  FN(0, fb, show);
  if (out) fclose(out), fclose(out_t);
  return 0;
}
