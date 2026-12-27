// Robo Sling: tries many shots in a copy of the world and takes the best
typedef struct { double val; float ang, pull, trick; int foes; } try_t;
static float last_t;
static double run_shot(float a, float p, float trick_t, int *left) {
  static world_t keep; keep = *W;
  int was = W->score, f0 = foes();
  W->ang = a, W->pull = p; launch();
  float extra = 0;
  while (!settled() && extra < 0.6f) { if (trick_t > 0 && W->t_fly >= trick_t) trick(); physics(); if (!foes()) extra += H; }
  int f = foes(); double v = (f0 - f) * 1000 + (W->score - was);
  last_t = W->t_fly; *W = keep; *left = f; return v;
}
static try_t solve(void) {
  try_t b = {-1e9, .5, .5, 0, 99};
  int nt = ammo() == 'R' ? 1 : 4;
  for (int i = 0; i <= 14; i++) for (int j = 0; j <= 9; j++) for (int k = 0; k < nt; k++) {
    int left; float a = i / 14.0f, p = j / 9.0f, t = k * 0.3f; double v = run_shot(a, p, t, &left);
    if (v > b.val) b = (try_t){v, a, p, t, left};
  }
  return b;
}
static try_t plan; static int plan_shot = -1; static int64_t t_go;
static void bot(void) {
  extern int g_state;
  if (g_state == 1 || g_state == 2) {
    int id = W->level * 100 + W->shot + W->hearts * 10000;
    if (id != plan_shot) { plan = solve(), plan_shot = id; t_go = T + 300000; }
    if (t_down) { if (T - down_since > 600000) release(), t_go = T + 250000; return; }
    if (T > t_go) point((g_state == 1 ? plan.ang : plan.pull) + jit());
  } else if (t_down) release();
  else if (plan.trick > 0 && W->t_fly >= plan.trick && !W->used) press();
}
static int check(void) {
  int bad = 0;
  W = calloc(1, sizeof *W); W->hearts = 3;
  for (int l = 1; l <= N_FORTS; l++) {
    W->level = l; load();
    int f0 = foes(); float worst = 0; world_t was = *W;
    W->awake = true;
    for (int k = 0; k < 400; k++) physics();
    for (int i = 2; i < W->n; i++) { float d = hypotf(W->b[i].x - was.b[i].x, W->b[i].y - was.b[i].y); if (!W->b[i].on) d = 99; if (was.b[i].floats) d = 0; if (d > worst) worst = d; }
    int still = foes(); load(); W->score = 0;
    char how[80] = ""; int shots = 0;
    while (ammo() && foes()) {
      try_t t = solve(); int n = strlen(how); snprintf(how + n, sizeof how - n, " %c>%d", ammo(), t.foes);
      W->ang = t.ang, W->pull = t.pull; launch(); float extra = 0;
      while (!settled() && extra < 0.6f) { if (t.trick > 0 && W->t_fly >= t.trick) trick(); physics(); if (!foes()) extra += H; }
      rest(); W->shot++, shots++;
    }
    bool ok = !foes() && still == f0 && worst < 2; bad += !ok;
    printf("fort %2d: %d bodies, moves %.2f px by itself, foes %d->%d;%s => %s\n", l, W->n, worst, f0, still, how, ok ? "ok" : "BAD");
  }
  return bad;
}
static void spread(void) {  // how much of the whole aiming range does something, per fort
  W = calloc(1, sizeof *W); W->hearts = 3;
  for (int l = 1; l <= N_FORTS; l++) {
    W->level = l; load(); int f0 = foes(), any = 0, all = 0, n = 0; double sum = 0, wait = 0, most = 0;
    for (int i = 0; i <= 40; i++) for (int j = 0; j <= 30; j++) { int left; run_shot(i / 40.0f, j / 30.0f, 0, &left); n++; any += left < f0; all += !left; sum += f0 - left; wait += last_t; if (last_t > most) most = last_t; }
    printf("fort %2d: %d foes, shot '%c': hits one %d%%, clears it %d%%, mean %.2f, a shot takes %.1f s, at most %.1f\n", l, f0, ammo(), any * 100 / n, all * 100 / n, sum / n, wait / n, most);
  }
}
