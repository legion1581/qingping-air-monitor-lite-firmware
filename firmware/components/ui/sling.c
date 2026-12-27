// Robo Sling (games.h): fling round robots at forts and knock out the rogue drones in them. The
// strip has one axis, so a shot takes two slides: the first sets the angle, the second the pull;
// a short tap keeps the last value. A touch in flight sets off the robot's trick: D dashes, B
// blows up. The blocks are rigid bodies that tip, slide and break (contacts solved with
// accumulated impulses, the way small 2-D engines do it). Nothing moves until something is hit,
// so a fort stands still while you aim.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "fonts.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "gamefx.h"
#include "games.h"
#include "gfx.h"

static const char *TAG = "sling";

#define TOP 13
#define GROUND 121
#define SLING_X 20
#define SLING_Y (GROUND - 24)
#define G 240.0f          // px/s2
#define H 0.01f           // s per physics step
#define ITER 8
#define MU 0.55f
#define ANG_MIN -0.15f
#define ANG_MAX 1.35f
#define V_MIN 90.0f
#define V_MAX 255.0f
#define MAX_BODY 22
#define MAX_CON 72
#define HARMLESS 28.0f    // an impulse up to this does no damage
#define BLAST_R 24
#define HEARTS 3
#define LIFT_US 70000
#define HIST 12
#define AWAY_US 120000000LL

enum { GROUND_B, WOOD, GLASS, STONE, FOE, BOT };
typedef struct {
  uint8_t kind;           // GROUND_B .. BOT
  bool on, round;
  float x, y, a, vx, vy, w, hw, hh, im, ii, hp, c, s;
} body_t;
typedef struct {
  uint8_t a, b, id;
  float x, y, nx, ny, pen, pn, pt, mn, mt, bias;
} con_t;
typedef struct {
  fx_t fx;
  gin_t in;
  body_t b[MAX_BODY];     // 0 the ground, 1 the robot
  con_t con[MAX_CON], old[MAX_CON];
  int n, n_con, n_old;
  bool awake, touched, used;
  float acc, t_fly, t_calm, t_hit;
  struct { int64_t t; float v; } hist[HIST];
  int hist_n;
  bool armed, moved;
  float v0, u0;
  int64_t t_press, t_level, t_won;
  float ang, pull;        // 0..1 each
  int level, hearts, score, shot, broken, slowest;
  char queue[8];
} world_t;
static world_t *W;

static int s_best = -1;
int game_sling_best(void) { return game_best("sling_best", &s_best); }

typedef enum { READY, ANGLE, PULL, OVER, FLY } state_t;

// ---- the forts: kind, centre x, height of the underside over the ground, width, height

typedef struct { char k; uint8_t x, b, w, h; } piece_t;
typedef struct { const char *shots; piece_t p[17]; } fort_t;
static const fort_t FORTS[] = {
    {"RRR", {{'w', 104, 0, 5, 18}, {'w', 126, 0, 5, 18}, {'w', 115, 18, 32, 5}, {'o', 115, 23, 10, 10}}},
    {"RRR", {{'w', 104, 0, 5, 16}, {'w', 126, 0, 5, 16}, {'w', 115, 16, 30, 5}, {'o', 115, 0, 10, 10},
             {'g', 107, 21, 5, 14}, {'g', 123, 21, 5, 14}, {'w', 115, 35, 24, 5}, {'o', 115, 21, 10, 10}}},
    {"DRR", {{'s', 88, 0, 8, 28}, {'o', 104, 0, 10, 10}, {'w', 130, 0, 5, 20}, {'w', 150, 0, 5, 20},
             {'w', 140, 20, 28, 5}, {'o', 140, 25, 10, 10}}},
    {"DRR", {{'g', 110, 0, 5, 20}, {'g', 130, 0, 5, 20}, {'w', 120, 20, 28, 5}, {'g', 112, 25, 5, 20},
             {'g', 128, 25, 5, 20}, {'w', 120, 45, 24, 5}, {'o', 120, 50, 10, 10}, {'o', 120, 0, 10, 10}}},
    {"RBR", {{'s', 104, 0, 6, 20}, {'s', 134, 0, 6, 20}, {'w', 119, 20, 40, 6}, {'o', 113, 0, 10, 10},
             {'o', 125, 0, 10, 10}, {'o', 119, 26, 10, 10}}},
    {"DRBR", {{'s', 96, 0, 10, 38}, {'o', 96, 38, 10, 10}, {'s', 134, 0, 10, 26}, {'o', 134, 26, 10, 10},
              {'o', 115, 0, 10, 10}}},
    {"RBDR", {{'w', 98, 0, 12, 12}, {'w', 111, 0, 12, 12}, {'w', 124, 0, 12, 12}, {'g', 104, 12, 12, 12},
              {'g', 118, 12, 12, 12}, {'w', 111, 24, 12, 12}, {'o', 111, 36, 10, 10}, {'o', 145, 0, 10, 10}}},
    {"DBRR", {{'w', 88, 0, 5, 20}, {'w', 108, 0, 5, 20}, {'s', 98, 20, 28, 5}, {'o', 98, 0, 10, 10},
              {'g', 130, 0, 5, 24}, {'g', 150, 0, 5, 24}, {'w', 140, 24, 28, 5}, {'o', 140, 0, 10, 10},
              {'o', 140, 29, 10, 10}}},
    {"RDB", {{'s', 98, 0, 8, 32}, {'s', 146, 0, 8, 32}, {'w', 122, 32, 60, 5}, {'o', 110, 37, 10, 10},
              {'o', 134, 37, 10, 10}, {'o', 122, 0, 10, 10}, {'g', 122, 37, 6, 16}}},
    {"DRBR", {{'s', 92, 0, 8, 22}, {'w', 114, 0, 5, 22}, {'w', 132, 0, 5, 22}, {'s', 153, 0, 8, 22},
               {'w', 103, 22, 30, 5}, {'w', 142, 22, 30, 5}, {'o', 103, 27, 10, 10}, {'o', 142, 27, 10, 10},
               {'o', 123, 0, 10, 10}, {'g', 92, 27, 5, 16}, {'g', 153, 27, 5, 16}}},
};
#define N_FORTS ((int)(sizeof FORTS / sizeof FORTS[0]))

// ---- physics

static void turn(body_t *b) { b->c = cosf(b->a), b->s = sinf(b->a); }

static body_t *add(uint8_t kind, float x, float y, float w, float h) {
  if (W->n >= MAX_BODY) return NULL;
  static const float DENS[] = {0, 0.010f, 0.009f, 0.018f, 0.012f, 0.034f}, HP[] = {0, 170, 45, 520, 14, 1e9f};
  body_t *b = &W->b[W->n++];
  *b = (body_t){.kind = kind, .on = true, .round = kind >= FOE, .x = x, .y = y, .hw = w / 2, .hh = h / 2, .hp = HP[kind]};
  float m = w * h * DENS[kind];
  if (m > 0) {
    b->im = 1 / m;
    b->ii = b->round ? 2 / (m * b->hw * b->hw) : 12 / (m * (w * w + h * h));
  }
  turn(b);
  return b;
}

static int foes(void) {
  int n = 0;
  for (int i = 0; i < W->n; i++) n += W->b[i].on && W->b[i].kind == FOE;
  return n;
}

typedef struct { float x, y, pen; uint8_t id; } hit_t;

// Two boxes; the normal goes from a to b. Up to two points.
static int box_box(const body_t *a, const body_t *b, float *nx, float *ny, hit_t *out) {
  const float ax[4][2] = {{a->c, a->s}, {-a->s, a->c}, {b->c, b->s}, {-b->s, b->c}};
  float dx = b->x - a->x, dy = b->y - a->y, best = -1e9f, sg = 1;
  int k = 0;
  for (int i = 0; i < 4; i++) {
    float d = dx * ax[i][0] + dy * ax[i][1];
    float pa = a->hw * fabsf(ax[i][0] * ax[0][0] + ax[i][1] * ax[0][1]) + a->hh * fabsf(ax[i][0] * ax[1][0] + ax[i][1] * ax[1][1]);
    float pb = b->hw * fabsf(ax[i][0] * ax[2][0] + ax[i][1] * ax[2][1]) + b->hh * fabsf(ax[i][0] * ax[3][0] + ax[i][1] * ax[3][1]);
    float sep = fabsf(d) - pa - pb;
    if (sep > 0) return 0;
    if (sep > best + (i ? 0.08f : 0)) best = sep, k = i, sg = d < 0 ? -1 : 1;
  }
  *nx = ax[k][0] * sg, *ny = ax[k][1] * sg;
  const body_t *r = k < 2 ? a : b, *o = k < 2 ? b : a;  // whose face, and whose edge meets it
  float fx = k < 2 ? *nx : -*nx, fy = k < 2 ? *ny : -*ny, tx = -fy, ty = fx;
  float front = (k & 1) ? r->hh : r->hw, side = (k & 1) ? r->hw : r->hh;
  float lx = -(fx * o->c + fy * o->s), ly = -(-fx * o->s + fy * o->c);  // the facing side of o
  float ex[2], ey[2];
  if (fabsf(lx) > fabsf(ly)) ex[0] = ex[1] = lx > 0 ? o->hw : -o->hw, ey[0] = -o->hh, ey[1] = o->hh;
  else ey[0] = ey[1] = ly > 0 ? o->hh : -o->hh, ex[0] = -o->hw, ex[1] = o->hw;
  float px[2], py[2], t[2];
  for (int i = 0; i < 2; i++) {
    px[i] = o->x + ex[i] * o->c - ey[i] * o->s, py[i] = o->y + ex[i] * o->s + ey[i] * o->c;
    t[i] = (px[i] - r->x) * tx + (py[i] - r->y) * ty;
  }
  float qx[2], qy[2];
  for (int i = 0; i < 2; i++) {  // clip to the face's ends
    int j = 1 - i;
    float u = t[i], lim = u > side ? side : u < -side ? -side : u, f = 0;
    if (lim != u) {
      if (fabsf(t[j] - u) < 1e-4f) return 0;
      f = (lim - u) / (t[j] - u);
      if (f < 0 || f > 1) return 0;
    }
    qx[i] = px[i] + (px[j] - px[i]) * f, qy[i] = py[i] + (py[j] - py[i]) * f;
  }
  int n = 0;
  for (int i = 0; i < 2; i++) {
    float sep = (qx[i] - r->x) * fx + (qy[i] - r->y) * fy - front;
    if (sep <= 0) out[n++] = (hit_t){qx[i], qy[i], -sep, (uint8_t)(k * 2 + i)};
  }
  return n;
}

static int ball_box(const body_t *o, const body_t *b, float *nx, float *ny, hit_t *out) {  // normal: ball to box
  float dx = o->x - b->x, dy = o->y - b->y, lx = dx * b->c + dy * b->s, ly = -dx * b->s + dy * b->c;
  float px = fmaxf(-b->hw, fminf(b->hw, lx)), py = fmaxf(-b->hh, fminf(b->hh, ly));
  float ex = lx - px, ey = ly - py, d = sqrtf(ex * ex + ey * ey), pen;
  if (d > o->hw) return 0;
  if (d > 1e-3f) {
    ex /= d, ey /= d, pen = o->hw - d;
  } else {  // the centre is inside: out by the nearest side
    float sx = b->hw - fabsf(lx), sy = b->hh - fabsf(ly);
    ex = sx < sy ? (lx < 0 ? -1 : 1) : 0, ey = sx < sy ? 0 : (ly < 0 ? -1 : 1);
    pen = o->hw + fminf(sx, sy);
  }
  *nx = -(ex * b->c - ey * b->s), *ny = -(ex * b->s + ey * b->c);
  *out = (hit_t){b->x + px * b->c - py * b->s, b->y + px * b->s + py * b->c, pen, 0};
  return 1;
}

static void collide(int i, int j) {
  body_t *a = &W->b[i], *b = &W->b[j];
  float ra = a->round ? a->hw : a->hw + a->hh, rb = b->round ? b->hw : b->hw + b->hh;
  if (i && (fabsf(a->x - b->x) > ra + rb || fabsf(a->y - b->y) > ra + rb)) return;
  if (!i && b->y + rb < GROUND) return;
  float nx = 0, ny = 0;
  hit_t h[2];
  int n = 0;
  if (a->round && b->round) {
    float dx = b->x - a->x, dy = b->y - a->y, d = sqrtf(dx * dx + dy * dy);
    if (d >= ra + rb || d < 1e-3f) return;
    nx = dx / d, ny = dy / d;
    h[0] = (hit_t){a->x + nx * ra, a->y + ny * ra, ra + rb - d, 0}, n = 1;
  } else if (a->round) {
    n = ball_box(a, b, &nx, &ny, h);
  } else if (b->round) {
    n = ball_box(b, a, &nx, &ny, h);
    nx = -nx, ny = -ny;
  } else {
    n = box_box(a, b, &nx, &ny, h);
  }
  for (int k = 0; k < n && W->n_con < MAX_CON; k++) {
    con_t *c = &W->con[W->n_con++];
    *c = (con_t){.a = i, .b = j, .id = h[k].id, .x = h[k].x, .y = h[k].y, .nx = nx, .ny = ny, .pen = h[k].pen};
    for (int m = 0; m < W->n_old; m++) {  // start from what held it a step ago
      const con_t *p = &W->old[m];
      if (p->a == i && p->b == j && p->id == c->id) { c->pn = p->pn, c->pt = p->pt; break; }
    }
  }
}

static void push(const con_t *c, float px, float py) {
  body_t *a = &W->b[c->a], *b = &W->b[c->b];
  a->vx -= px * a->im, a->vy -= py * a->im, a->w -= ((c->x - a->x) * py - (c->y - a->y) * px) * a->ii;
  b->vx += px * b->im, b->vy += py * b->im, b->w += ((c->x - b->x) * py - (c->y - b->y) * px) * b->ii;
}

static float slip(const con_t *c, float dx, float dy) {  // speed of b against a along (dx, dy)
  const body_t *a = &W->b[c->a], *b = &W->b[c->b];
  float vx = b->vx - b->w * (c->y - b->y) - a->vx + a->w * (c->y - a->y);
  float vy = b->vy + b->w * (c->x - b->x) - a->vy - a->w * (c->x - a->x);
  return vx * dx + vy * dy;
}

static float eff(const con_t *c, float dx, float dy) {
  const body_t *a = &W->b[c->a], *b = &W->b[c->b];
  float ka = (c->x - a->x) * dy - (c->y - a->y) * dx, kb = (c->x - b->x) * dy - (c->y - b->y) * dx;
  return 1 / (a->im + b->im + ka * ka * a->ii + kb * kb * b->ii);
}

static void broke(body_t *b) {
  static const int PTS[] = {0, 20, 10, 40, 100, 0};
  b->on = false;
  W->score += PTS[b->kind];
  if (b->kind != FOE) W->broken++;
  fx_burst(&W->fx, W->in.now, b->x, b->y, b->kind == FOE ? 9 : 6, b->kind == FOE ? 90 : 65, 160);
  if (b->kind == FOE) fx_pop(&W->fx, W->in.now, b->x, b->y - 14, "+100");
}

static void hurt(body_t *b, float d) {
  if (!b->on || b->kind == GROUND_B || b->kind == BOT || d <= 0) return;
  b->hp -= d;
  if (b->hp <= 0) broke(b);
}

static void blast(float x, float y) {
  W->awake = true;
  for (int i = 2; i < W->n; i++) {
    body_t *b = &W->b[i];
    if (!b->on) continue;
    float dx = b->x - x, dy = b->y - y, d = sqrtf(dx * dx + dy * dy) + 0.1f;
    float reach = d - fminf(b->hw, b->hh);
    if (reach > BLAST_R) continue;
    float k = 1 - fmaxf(0, reach) / (BLAST_R * 1.4f);
    b->vx += dx / d * 130 * k, b->vy += dy / d * 130 * k - 30 * k, b->w += (dx > 0 ? 3 : -3) * k;
    hurt(b, 230 * k);
  }
  W->b[1].on = false;
  fx_burst(&W->fx, W->in.now, x, y, 22, 150, 0);
  fx_shake(&W->fx, W->in.now, 260);
}

static char ammo(void) { return W->queue[W->shot]; }

static void trick(void) {
  body_t *b = &W->b[1];
  if (W->used || !b->on) return;
  if (ammo() == 'B') {
    W->used = true;
    blast(b->x, b->y);
  } else if (ammo() == 'D' && !W->touched) {
    W->used = true;
    float v = sqrtf(b->vx * b->vx + b->vy * b->vy) + 1;
    b->vx *= 1 + 130 / v, b->vy *= 1 + 130 / v;
    for (int i = 0; i < 6; i++) fx_puff(&W->fx, W->in.now, b->x, b->y, -b->vx * frand(0.1f, 0.5f), -b->vy * 0.3f + frand(-25, 25), 300);
  }
}

static void physics(void) {
  body_t *bot = &W->b[1];
  W->t_fly += H;
  for (int i = 1; i < W->n; i++) {
    body_t *b = &W->b[i];
    if (b->on && (i == 1 || W->awake)) b->vy += G * H;
  }
  memcpy(W->old, W->con, sizeof(con_t) * W->n_con);
  W->n_old = W->n_con, W->n_con = 0;
  if (!W->awake && bot->on) {  // the first touch wakes the fort
    for (int j = 2; j < W->n; j++) if (W->b[j].on) collide(1, j);
    W->awake = W->n_con > 0;
    W->n_con = 0;
  }
  for (int i = 0; i < (W->awake ? W->n : 1); i++) {
    for (int j = i + 1; W->b[i].on && j < (W->awake ? W->n : 2); j++) if (W->b[j].on) collide(i, j);
  }
  if (W->n_con && bot->on) {
    for (int k = 0; k < W->n_con && !W->touched; k++) if (W->con[k].a == 1 || W->con[k].b == 1) W->touched = true, W->t_hit = W->t_fly;
  }
  for (int k = 0; k < W->n_con; k++) {
    con_t *c = &W->con[k];
    c->mn = eff(c, c->nx, c->ny), c->mt = eff(c, -c->ny, c->nx);
    c->bias = 0.18f / H * fmaxf(0, c->pen - 0.12f);
    if (c->bias > 60) c->bias = 60;
    float v = slip(c, c->nx, c->ny);
    if (v < -45 && (c->a == 1 || c->b == 1)) c->bias = fmaxf(c->bias, -0.28f * v);  // a robot bounces a little
    push(c, c->nx * c->pn - c->ny * c->pt, c->ny * c->pn + c->nx * c->pt);
  }
  for (int it = 0; it < ITER; it++) {
    for (int k = 0; k < W->n_con; k++) {
      con_t *c = &W->con[k];
      float p = c->mn * (c->bias - slip(c, c->nx, c->ny)), was = c->pn;
      c->pn = fmaxf(0, was + p), p = c->pn - was;
      push(c, c->nx * p, c->ny * p);
      p = -c->mt * slip(c, -c->ny, c->nx), was = c->pt;
      c->pt = fmaxf(-MU * c->pn, fminf(MU * c->pn, was + p)), p = c->pt - was;
      push(c, -c->ny * p, c->nx * p);
    }
  }
  for (int k = 0; k < W->n_con; k++) {
    float d = W->con[k].pn - HARMLESS;
    if (d > 0) hurt(&W->b[W->con[k].a], d), hurt(&W->b[W->con[k].b], d);
  }
  float fastest = 0;
  for (int i = 1; i < W->n; i++) {
    body_t *b = &W->b[i];
    if (!b->on || (i > 1 && !W->awake)) continue;
    b->w *= b->round ? 0.985f : 0.998f;
    if (b->round && b->y + b->hw > GROUND - 1) b->vx *= 0.975f, b->w *= 0.975f;  // rolling out
    b->x += b->vx * H, b->y += b->vy * H, b->a += b->w * H;
    turn(b);
    if (b->x > GFX_W + 14 || b->x < -14) {
      if (b->kind == FOE) broke(b);
      b->on = false;
    }
    float v = fabsf(b->vx) + fabsf(b->vy) + fabsf(b->w) * 5;
    if (i == 1 && W->touched && W->t_fly - W->t_hit > 1.2f) continue;  // nobody waits for a rolling robot
    if (v > fastest) fastest = v;
  }
  W->t_calm = fastest < 7 ? W->t_calm + H : 0;
  if (ammo() == 'B' && !W->used && W->touched && W->t_fly - W->t_hit > 0.45f) trick();
}

static bool settled(void) { return W->t_calm > 0.35f || W->t_fly > 7.0f; }

// ---- rounds

static void load(void) {
  const fort_t *f = &FORTS[(W->level - 1) % N_FORTS];
  W->n = W->n_con = W->shot = 0;
  add(GROUND_B, GFX_W / 2, GROUND + 20, 500, 40);
  add(BOT, SLING_X, SLING_Y, 9, 9)->on = false;
  for (int i = 0; i < 17 && f->p[i].k; i++) {
    const piece_t *p = &f->p[i];
    add(p->k == 'w' ? WOOD : p->k == 'g' ? GLASS : p->k == 's' ? STONE : FOE, p->x, GROUND - p->b - p->h / 2.0f, p->w, p->h);
  }
  strlcpy(W->queue, f->shots, sizeof W->queue);
  size_t len = strlen(W->queue);
  if (W->level > N_FORTS && len > 2) W->queue[len - 1] = 0;  // the second time round: a shot less
  W->awake = false;
  W->armed = false;
  W->t_won = 0;
  W->t_level = W->in.now;
}

static void velocity(float *vx, float *vy) {
  float a = ANG_MIN + W->ang * (ANG_MAX - ANG_MIN), v = V_MIN + W->pull * (V_MAX - V_MIN);
  *vx = v * cosf(a), *vy = -v * sinf(a);
}

static void launch(void) {
  body_t *b = &W->b[1];
  int n = W->n;
  W->n = 1;
  b = add(BOT, SLING_X, SLING_Y, 9, 9);
  W->n = n;
  velocity(&b->vx, &b->vy);
  b->w = 6;
  W->awake = W->touched = W->used = false;
  W->acc = W->t_fly = W->t_calm = 0;
  W->n_con = 0;
}

static void rest(void) {  // all still: ready for the next shot
  if (W->b[1].on) fx_burst(&W->fx, W->in.now, W->b[1].x, W->b[1].y, 6, 45, 0);
  W->b[1].on = W->awake = false;
  for (int i = 1; i < W->n; i++) W->b[i].vx = W->b[i].vy = W->b[i].w = 0;
  W->n_con = 0;
}

// Follows the finger for one of the two values; true when it lifts. It takes over only once the
// finger moves or stays: a short tap keeps the value.
static bool slide(float *v) {
  const gin_t *in = &W->in;
  if (in->finger >= 0) {
    if (in->press || !W->armed) {
      W->armed = true, W->moved = false;
      W->hist_n = 0, W->u0 = in->finger, W->t_press = in->now;
    }
    if (!W->moved && (fabsf(in->finger - W->u0) > 0.04f || in->now - W->t_press > 200000)) W->moved = true;
    if (W->moved) *v += (in->finger - *v) * (1.0f - expf(-in->dt * 18.0f));
    W->hist[W->hist_n++ % HIST] = (typeof(W->hist[0])){in->now, *v};
    return false;
  }
  if (!W->armed) return false;
  W->armed = false;
  for (int i = 1; i <= W->hist_n && i <= HIST; i++) {
    *v = W->hist[(W->hist_n - i) % HIST].v;
    if (in->now - W->hist[(W->hist_n - i) % HIST].t >= LIFT_US) break;
  }
  return true;
}

static state_t step(state_t st) {
  int64_t now = W->in.now;
  if (st == ANGLE) return slide(&W->ang) ? PULL : ANGLE;
  if (st == PULL) {
    if (!slide(&W->pull)) return PULL;
    launch();
    return FLY;
  }
  if (W->in.press) trick();
  W->acc += W->in.dt;
  int64_t t0 = esp_timer_get_time();
  while (W->acc >= H) W->acc -= H, physics();
  int took = (int)(esp_timer_get_time() - t0);
  if (took > W->slowest) W->slowest = took;
  int left = foes();
  if (!left && !W->t_won) W->t_won = now;
  if (left ? !settled() : now - W->t_won < 1100000) return FLY;
  ESP_LOGI(TAG, "shot %d%c: %d left, physics took up to %d us a frame", W->shot + 1, ammo(), left, W->slowest);
  W->slowest = 0;
  rest();
  W->shot++;
  if (!left) {
    int spare = (int)strlen(W->queue) - W->shot;
    W->score += 150 * spare;
    ESP_LOGI(TAG, "level %d done with %d to spare, %d points", W->level, spare, W->score);
    W->level++;
    load();
    if (spare) {
      char s[12];
      snprintf(s, sizeof s, "+%d", 150 * spare);
      fx_pop(&W->fx, now, 40, 70, s);
    }
  } else if (!ammo()) {
    fx_shake(&W->fx, now, 250);
    if (--W->hearts <= 0) return OVER;
    load();  // the same fort again
  }
  W->armed = false;
  return ANGLE;
}

// ---- drawing

static void draw_box(const body_t *b) {
  float rx = b->hw * fabsf(b->c) + b->hh * fabsf(b->s), ry = b->hw * fabsf(b->s) + b->hh * fabsf(b->c);
  for (int y = (int)floorf(b->y - ry); y <= (int)(b->y + ry); y++) {
    if (y < TOP || y >= GFX_H) continue;
    for (int x = (int)floorf(b->x - rx); x <= (int)(b->x + rx); x++) {
      if (x < 0 || x >= GFX_W) continue;
      float dx = x + 0.5f - b->x, dy = y + 0.5f - b->y;
      float u = dx * b->c + dy * b->s, v = -dx * b->s + dy * b->c;
      float eu = b->hw - fabsf(u), ev = b->hh - fabsf(v);
      if (eu < 0 || ev < 0) continue;
      bool on = eu < 1 || ev < 1;
      float along = b->hw > b->hh ? u : v, across = b->hw > b->hh ? v : u;
      if (b->kind == STONE) on = on || !(fabsf(across) < 1 && ((int)(along + 64) % 7) < 2);  // solid, pitted
      else if (b->kind == WOOD) on = on || (fabsf(across) < 0.6f && ((int)(along + 64) % 6) < 4);  // grain
      else on = on && ((int)(u + 64) + (int)(v + 64)) % 4 != 0;  // glass: a light outline
      if (on) gfx_pixel(x, y, 15);
    }
  }
}

static void draw_foe(int x, int y, int64_t now) {  // a rogue drone: aerial, slanted eyes
  for (int j = -5; j <= 5; j++) {
    for (int i = -5; i <= 5; i++) {
      int d = i * i + j * j;
      if (d <= 28) gfx_pixel(x + i, y + j, d > 17 ? 15 : 0);
    }
  }
  if ((now / 1000 + x * 97) % 2600 > 140) {
    gfx_pixel(x - 3, y - 2, 15), gfx_pixel(x - 2, y - 1, 15), gfx_pixel(x - 2, y, 15);
    gfx_pixel(x + 3, y - 2, 15), gfx_pixel(x + 2, y - 1, 15), gfx_pixel(x + 2, y, 15);
  }
  gfx_hline(x - 1, y + 3, 3, 15);
  gfx_pixel(x, y - 6, 15), gfx_pixel(x - 1, y - 7, 15), gfx_pixel(x + 1, y - 7, 15);
}

static void draw_bot(int x, int y, char kind, int64_t now) {  // 9 x 9 round x, y
  for (int j = -4; j <= 4; j++) {
    for (int i = -4; i <= 4; i++) if (i * i + j * j <= 19) gfx_pixel(x + i, y + j, 15);
  }
  if (kind == 'B') {  // a bolt-headed one with a fuse
    gfx_fill(x - 1, y - 2, 2, 5, 0), gfx_fill(x + 1, y - 2, 1, 2, 0), gfx_fill(x + 1, y + 1, 1, 2, 0);
    gfx_pixel(x + 1, y - 5, 15);
    if ((now / 90000) & 1) gfx_pixel(x + 2, y - 6, 15), gfx_pixel(x + 3, y - 5, 15);
  } else if (kind == 'D') {  // an arrow
    gfx_pixel(x - 1, y - 2, 0), gfx_pixel(x, y - 1, 0), gfx_pixel(x + 1, y, 0), gfx_pixel(x, y + 1, 0), gfx_pixel(x - 1, y + 2, 0);
    gfx_pixel(x - 5, y - 2, 15), gfx_pixel(x - 5, y + 2, 15);
  } else {  // a visor
    gfx_fill(x - 1, y - 2, 4, 2, 0);
    gfx_pixel(x + 1, y - 1, 15);
  }
}

static void line(float x0, float y0, float x1, float y1) {
  int n = (int)fmaxf(fabsf(x1 - x0), fabsf(y1 - y0)) + 1;
  for (int i = 0; i <= n; i++) gfx_pixel((int)lroundf(x0 + (x1 - x0) * i / n), (int)lroundf(y0 + (y1 - y0) * i / n), 15);
}

static void draw_sling(state_t st, int64_t now) {
  float vx, vy;
  velocity(&vx, &vy);
  float v = sqrtf(vx * vx + vy * vy), back = 4 + 11 * W->pull;
  float bx = SLING_X - vx / v * back, by = SLING_Y - vy / v * back;
  bool loaded = (st == ANGLE || st == PULL) && ammo();
  if (loaded) line(SLING_X + 3, SLING_Y - 1, bx, by);
  for (int k = 0; k < 2; k++) line(SLING_X + k, GROUND - 1, SLING_X + k, SLING_Y + 7);
  line(SLING_X, SLING_Y + 7, SLING_X - 4, SLING_Y - 2), line(SLING_X + 1, SLING_Y + 7, SLING_X + 5, SLING_Y - 2);
  if (!loaded) return;
  draw_bot((int)lroundf(bx), (int)lroundf(by), ammo(), now);
  line(SLING_X - 4, SLING_Y - 1, bx - 3, by);
  float x = SLING_X, y = SLING_Y;
  for (int i = 1; i < 48; i++) {  // the first half second of the way
    vy += G * H, x += vx * H, y += vy * H;
    if (y > GROUND - 2) break;
    if (i % 5 == 0) gfx_pixel((int)x, (int)y, 15), gfx_pixel((int)x + 1, (int)y, 15);
  }
}

static void draw(state_t st, bool new_best, int64_t now) {
  gfx_clear();
  char s[24];
  if (st != OVER) {
    for (int x = 0; x < GFX_W; x += 6) gfx_hline(x, GROUND, 4, 15);
    for (int x = 3; x < GFX_W; x += 13) gfx_pixel(x, GROUND + 3 + x % 3, 15);
    if (st != READY) draw_sling(st, now);
    for (int i = 2; i < W->n; i++) {
      const body_t *b = &W->b[i];
      if (!b->on) continue;
      if (b->kind == FOE) draw_foe((int)lroundf(b->x - 0.5f), (int)lroundf(b->y - 0.5f), now);
      else draw_box(b);
    }
    if (st == FLY && W->b[1].on) draw_bot((int)lroundf(W->b[1].x), (int)lroundf(W->b[1].y - 0.5f), ammo(), now);
    fx_draw(&W->fx, now);
  }
  if (st != READY) {
    gfx_fill(0, 0, GFX_W, TOP - 1, 0);
    for (int x = 0; x < GFX_W; x += 3) gfx_pixel(x, TOP - 1, 15);
    snprintf(s, sizeof s, "%d", W->score);
    gfx_text(&font_small, 2, 0, s, 15, GFX_LEFT);
    snprintf(s, sizeof s, "level %d", W->level);
    gfx_text(&font_small, GFX_W / 2, 0, s, 15, GFX_CENTER);
    for (int i = 0; i < W->hearts; i++) {
      int x = GFX_W - 8 - i * 9;
      gfx_fill(x, 4, 2, 2, 15), gfx_fill(x + 4, 4, 2, 2, 15), gfx_fill(x, 5, 6, 2, 15), gfx_hline(x + 1, 7, 4, 15), gfx_hline(x + 2, 8, 2, 15);
    }
  }
  if (st == ANGLE || st == PULL || st == FLY) {
    for (int i = W->shot + 1, x = 8; W->queue[W->shot] && W->queue[i]; i++, x += 13) draw_bot(x, TOP + 9, W->queue[i], now);
  }
  if (st == ANGLE || st == PULL) {
    float t = st == ANGLE ? W->ang : W->pull;
    gfx_text(&font_small, 2, TOP + 15, st == ANGLE ? "angle" : "pull", 15, GFX_LEFT);
    gfx_frame(2, TOP + 28, 32, 5, 15);
    gfx_fill(4, TOP + 30, 1 + (int)(27 * t), 1, 15);
  }
  if (st == READY) {
    game_card(TOP, 62);
    gfx_text(&font_medium, GFX_W / 2, 10, "Robo Sling", 15, GFX_CENTER);
    gfx_text(&font_small, GFX_W / 2, 30, "slide the angle, then the pull", 15, GFX_CENTER);
    gfx_text(&font_small, GFX_W / 2, 41, "touch in flight for the trick", 15, GFX_CENTER);
    snprintf(s, sizeof s, "best %d", s_best);
    gfx_text(&font_small, GFX_W / 2, 54, s, 15, GFX_CENTER);
  } else if (st == OVER) {
    game_card(TOP + 4, 100);
    gfx_text(&font_medium, GFX_W / 2, 26, new_best ? "New best!" : "Game over", 15, GFX_CENTER);
    snprintf(s, sizeof s, "%d", W->score);
    gfx_text(&font_medium, GFX_W / 2, 48, s, 15, GFX_CENTER);
    gfx_text(&font_small, GFX_W / 2, 76, "tap to play again", 15, GFX_CENTER);
    gfx_text(&font_small, GFX_W / 2, 88, "hold the middle to leave", 15, GFX_CENTER);
  } else if (now - W->t_level < 1100000) {
    snprintf(s, sizeof s, "Level %d", W->level);
    gfx_text(&font_medium, GFX_W / 2 + 14, 24, s, 15, GFX_CENTER);
  }
}

// ---- the game

static bool save(void) {
  bool best = W->score > s_best;
  if (best) game_save_best("sling_best", &s_best, W->score);
  ESP_LOGI(TAG, "over at %d, level %d (best %d)", W->score, W->level, s_best);
  return best;
}

void game_sling(QueueHandle_t q, uint8_t *fb, void (*show)(const uint8_t *fb)) {
  game_sling_best();
  W = heap_caps_calloc(1, sizeof *W, MALLOC_CAP_SPIRAM);
  if (!W) return;
  gin_init(&W->in);
  W->level = 1;
  load();
  state_t st = READY;
  bool new_best = false;
  int64_t t_over = 0;
  ESP_LOGI(TAG, "Robo Sling");
  while (gin_step(&W->in, q, st == READY || st == OVER)) {
    int64_t now = W->in.now;
    if ((st == READY && W->in.tap) || (st == OVER && gin_again(&W->in, t_over))) {
      W->level = 1, W->score = 0, W->hearts = HEARTS, W->ang = 0.45f, W->pull = 0.6f, new_best = false;
      load();
      st = ANGLE;
    } else if (st != READY && st != OVER) {
      st = step(st);
      if (st == OVER) {
        t_over = now;
        gin_over(&W->in);
        new_best = save();
      } else if (now - W->in.t_input > AWAY_US) {
        save();
        break;
      }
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
