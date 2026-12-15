/**
 * lander_game.c — 遊戲核心：地形、物理、武器、敵人、降落判定
 * 固定步長（SIM_DT）、全靜態記憶體，無動態配置。
 */
#include "lander_game.h"
#include <math.h>
#include <string.h>

#define DEG2RAD 0.01745329252f

static float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }
static float smooth01(float t) { t = clampf(t, 0.0f, 1.0f); return t * t * (3.0f - 2.0f * t); }

/* ======================================================================
 *  地形 / 路線
 * ====================================================================== */
float game_ground_h(const game_t *g, float x)
{
    if (x <= 0.0f) return g->terrain[0] * 0.1f;
    float fi = x / (float)TERRAIN_STEP_M;
    int i = (int)fi;
    if (i >= TERRAIN_PTS - 1) return g->terrain[TERRAIN_PTS - 1] * 0.1f;
    float f = fi - (float)i;
    return ((float)g->terrain[i] + (float)(g->terrain[i + 1] - g->terrain[i]) * f) * 0.1f;
}

float game_route_y(const game_t *g, float x)
{
    if (g->n_wp == 0) return 0.0f;
    if (x <= (float)g->wp_x[0]) return g->wp_y[0] * 0.1f;
    for (int k = 0; k + 1 < g->n_wp; k++) {
        if (x < (float)g->wp_x[k + 1]) {
            float t = (x - (float)g->wp_x[k]) / (float)(g->wp_x[k + 1] - g->wp_x[k]);
            return ((float)g->wp_y[k] + (float)(g->wp_y[k + 1] - g->wp_y[k]) * t) * 0.1f;
        }
    }
    return g->wp_y[g->n_wp - 1] * 0.1f;
}

static void build_terrain(game_t *g)
{
    const float pad_x0 = PAD_CENTER_M - PAD_HALF_M;
    const float pad_x1 = PAD_CENTER_M + PAD_HALF_M;
    for (int i = 0; i < TERRAIN_PTS; i++) {
        float x = (float)(i * TERRAIN_STEP_M);
        float h = 120.0f + 45.0f * sinf(x * 0.0021f + 0.7f)
                         + 30.0f * sinf(x * 0.0057f + 2.1f)
                         + 14.0f * sinf(x * 0.0141f + 4.0f);
        if (x >= 5400.0f && x <= pad_x0) {             /* 進場前逐漸壓平到台高 */
            float b = smooth01((x - 5400.0f) / (pad_x0 - 5400.0f));
            h = h * (1.0f - b) + PAD_HEIGHT_M * b;
        } else if (x > pad_x0 && x < pad_x1) {
            h = PAD_HEIGHT_M;
        } else if (x >= pad_x1) {                      /* 台後方升起山丘，擋住出界 */
            float b = smooth01((x - pad_x1) / 360.0f);
            h = PAD_HEIGHT_M * (1.0f - b) + (h + 80.0f * b) * b;
        }
        g->terrain[i] = (int16_t)lroundf(h * 10.0f);
    }
    if (STATION_ENABLED) {                             /* 中繼站：以該處原地形高度為台高，兩側逐漸壓平 */
        int ci = (int)lroundf(STN_X_M / (float)TERRAIN_STEP_M);
        float sh = (float)g->terrain[ci] * 0.1f;
        for (int i = 0; i < TERRAIN_PTS; i++) {
            float d = fabsf((float)(i * TERRAIN_STEP_M) - STN_X_M);
            if (d > STN_HALF_M + STN_BLEND_M) continue;
            float h = (float)g->terrain[i] * 0.1f;
            if (d > STN_HALF_M + 0.1f) { float b = smooth01((d - STN_HALF_M) / STN_BLEND_M); h = sh * (1.0f - b) + h * b; }
            else h = sh;
            g->terrain[i] = (int16_t)lroundf(h * 10.0f);
        }
        g->stn_h = sh;
    }
    /* 確保台面精確平坦 */
    for (int i = 0; i < TERRAIN_PTS; i++) {
        float x = (float)(i * TERRAIN_STEP_M);
        if (x >= pad_x0 - 0.1f && x <= pad_x1 + 0.1f) g->terrain[i] = (int16_t)(PAD_HEIGHT_M * 10.0f);
    }
}

static void build_route(game_t *g)
{
    static const uint16_t xs[] = { 300, 1100, 1900, 2700, 3500, 4300, 5100, 5700, 6000 };
    g->n_wp = (uint8_t)(sizeof(xs) / sizeof(xs[0]));
    for (int k = 0; k < g->n_wp; k++) {
        float x = (float)xs[k], hmax = 0.0f;
        for (float s = -300.0f; s <= 300.0f; s += 20.0f) {
            float h = game_ground_h(g, x + s);
            if (h > hmax) hmax = h;
        }
        float y = hmax + 110.0f;
        if (k == g->n_wp - 2) y = PAD_HEIGHT_M + 160.0f;   /* 進場點 */
        if (k == g->n_wp - 1) y = PAD_HEIGHT_M + 70.0f;    /* 降落台正上方 */
        g->wp_x[k] = xs[k];
        g->wp_y[k] = (int16_t)lroundf(y * 10.0f);
    }
}

static void spawn(game_t *g, int idx, uint8_t kind, float x, float y_off)
{
    ent_t *e = &g->ents[idx];
    e->alive = 1; e->kind = kind;
    e->x0 = x; e->y0 = game_route_y(g, x) + y_off;
    e->x = e->x0; e->y = e->y0;
    e->hp = (kind == EK_ROCK) ? 2 : 1;
    e->r  = (kind == EK_ROCK) ? 14.0f : 9.0f;
    e->ph = (float)idx * 1.7f;
}

static void build_enemies(game_t *g)
{
    int n = 0;
    spawn(g, n++, EK_ROCK,  1000.0f,   8.0f);
    spawn(g, n++, EK_DRONE, 1600.0f, -12.0f);
    spawn(g, n++, EK_ROCK,  2200.0f, -15.0f);
    spawn(g, n++, EK_DRONE, 2800.0f,  10.0f);
    spawn(g, n++, EK_ROCK,  3400.0f,  12.0f);
    spawn(g, n++, EK_DRONE, 4000.0f,   0.0f);
    spawn(g, n++, EK_ROCK,  4600.0f,  -8.0f);
    spawn(g, n++, EK_DRONE, 5000.0f,  14.0f);
    spawn(g, n++, EK_ROCK,  5350.0f,   0.0f);
}

/* ======================================================================
 *  初始化
 * ====================================================================== */
void game_init(game_t *g)
{
    memset(g, 0, sizeof(*g));
    build_terrain(g);
    build_route(g);
    build_enemies(g);
    g->phase = PH_TITLE;
    g->x = 100.0f;
    g->y = game_route_y(g, 100.0f);
    g->vx = 12.0f;
    g->fuel = 100.0f;
    g->hull = HULL_MAX;
    g->gear_pos = 0.0f;
    g->agent = AGENT_CHARGES;
    g->em_eta = -1.0f;
    g->rng = 0x2545F491u;
    g->fuel = START_FUEL_PCT;
    g->cargo = STATION_ENABLED ? 1 : 0;
}

void game_reset(game_t *g)
{
    uint8_t  sys = g->sys_flags;
    uint16_t fr  = g->frame;
    uint32_t rng = g->rng;                 /* 保留亂數狀態，下一趟起火時機才會不同 */
    game_init(g);
    g->sys_flags = sys;
    g->frame = fr;
    if (rng) g->rng = rng;
}

void game_seed(game_t *g, uint32_t seed)
{
    g->rng ^= seed * 2654435761u;
    if (g->rng == 0) g->rng = 1;
}

static float rnd01(game_t *g)              /* xorshift32 → [0,1) */
{
    uint32_t x = g->rng;
    x ^= x << 13; x ^= x >> 17; x ^= x << 5;
    g->rng = x ? x : 1;
    return (float)(g->rng >> 8) / 16777216.0f;
}

/* 每趟隨機排列障礙：把 [OBST_X_MIN, OBST_X_MAX] 切成 n 段，每段內隨機取一個位置（保證不會擠在一起） */
static void randomize_obstacles(game_t *g)
{
    memset(g->ents, 0, sizeof(g->ents));
    int n = OBST_MIN + (int)(rnd01(g) * (float)(OBST_MAX - OBST_MIN + 1));
    if (n > OBST_MAX) n = OBST_MAX;
    float seg = (OBST_X_MAX - OBST_X_MIN) / (float)n;
    for (int i = 0; i < n && i < ENT_MAX; i++) {
        float x   = OBST_X_MIN + ((float)i + 0.15f + 0.7f * rnd01(g)) * seg;
        uint8_t k = (rnd01(g) < OBST_DRONE_PROB) ? EK_DRONE : EK_ROCK;
        float yo  = (rnd01(g) - 0.5f) * 50.0f;                 /* 相對航線高度 ±25 m */
        if (STATION_ENABLED && fabsf(x - STN_X_M) < STN_HALF_M + 160.0f) continue;     /* 中繼站附近保持淨空 */
        spawn(g, i, k, x, yo);
    }
}

static void plan_emergencies(game_t *g)
{
    randomize_obstacles(g);
    g->em_next = 0; g->em_type = EM_NONE; g->em_level = 0.0f; g->spray_t = 0.0f;
    float r0 = rnd01(g), r1 = rnd01(g), r2 = rnd01(g), r3 = rnd01(g);
    /* 這一趟飛行是否有緊急狀態：機率 EM_RUN_PROB（沒中的話整趟都平安） */
    int run_has = EMERGENCY_ENABLED && (r0 < EM_RUN_PROB);
    g->em_trig_x[0]  = (uint16_t)(EM1_MIN_X + r1 * EM1_SPAN_X);
    g->em_trig_en[0] = run_has ? 1 : 0;
    g->em_trig_x[1]  = (uint16_t)(EM2_MIN_X + r2 * EM2_SPAN_X);
    g->em_trig_en[1] = (run_has && r3 < EM2_PROB) ? 1 : 0;
}

uint8_t game_gear_state(const game_t *g)
{
    if (g->gear_dir > 0) return GEAR_DEPLOYING;
    if (g->gear_dir < 0) return GEAR_RETRACTING;
    return (g->gear_pos >= 0.999f) ? GEAR_DOWN : GEAR_UP;
}

/* ======================================================================
 *  內部功能
 * ====================================================================== */
static float wind_velocity(float x, float t)
{
    float calm = 1.0f - 0.7f * smooth01((x - 5500.0f) / 400.0f);   /* 降落台附近風變小 */
    return calm * (8.0f * sinf(x * 0.0011f + 0.5f) + 3.5f * sinf(t * 0.37f + x * 0.0033f));
}

static void spawn_boom(game_t *g, float x, float y)
{
    for (int i = 0; i < BOOM_MAX; i++) {
        if (!g->booms[i].alive) { g->booms[i].alive = 1; g->booms[i].x = x; g->booms[i].y = y; g->booms[i].age = 0; return; }
    }
}

static void fire_bullet(game_t *g)
{
    for (int i = 0; i < BULLET_MAX; i++) {
        bullet_t *b = &g->bullets[i];
        if (b->alive) continue;
        float dir = g->facing_left ? -1.0f : 1.0f;
        float ca = cosf(g->gun_deg * DEG2RAD), sa = sinf(g->gun_deg * DEG2RAD);
        b->alive = 1;
        b->x = g->x + dir * (6.0f + 10.0f * ca);
        b->y = g->y + LANDER_BODY_H_M + 10.0f * sa;
        b->vx = dir * BULLET_SPEED * ca + g->vx;
        b->vy = BULLET_SPEED * sa + g->vy;
        b->life = BULLET_LIFE_S;
        return;
    }
}

static void update_entities(game_t *g, float dt)
{
    for (int i = 0; i < ENT_MAX; i++) {
        ent_t *e = &g->ents[i];
        if (!e->alive) continue;
        if (e->kind == EK_DRONE) {
            e->x = e->x0 + 60.0f * sinf(0.4f * g->time_s + e->ph);
            e->y = e->y0 + 25.0f * sinf(0.9f * g->time_s + e->ph);
        }
    }
    for (int i = 0; i < BULLET_MAX; i++) {
        bullet_t *b = &g->bullets[i];
        if (!b->alive) continue;
        b->x += b->vx * dt;
        b->y += b->vy * dt;
        b->life -= dt;
        if (b->life <= 0.0f || b->x < 0.0f || b->x > WORLD_LEN_M || b->y < game_ground_h(g, b->x)) { b->alive = 0; continue; }
        for (int k = 0; k < ENT_MAX; k++) {
            ent_t *e = &g->ents[k];
            if (!e->alive) continue;
            float dx = b->x - e->x, dy = b->y - e->y, rr = e->r + 1.5f;
            if (dx * dx + dy * dy <= rr * rr) {
                b->alive = 0;
                if (e->hp > 0) e->hp--;
                if (e->hp == 0) {
                    e->alive = 0;
                    spawn_boom(g, e->x, e->y);
                    g->kills++;
                    g->score += (e->kind == EK_DRONE) ? 50 : 30;
                }
                break;
            }
        }
    }
    for (int i = 0; i < BOOM_MAX; i++) {
        boom_t *m = &g->booms[i];
        if (!m->alive) continue;
        m->age += dt;
        if (m->age >= BOOM_LIFE_S) m->alive = 0;
    }
}

static void finish_crash(game_t *g, crash_t why, float ground)
{
    g->phase = PH_CRASHED;
    g->crash = why;
    g->end_t = 0.0f;
    g->vx = g->vy = 0.0f;
    if (why != CR_OOB && why != CR_HULL && why != CR_FIRE) g->y = ground;
    g->throttle = 0.0f;
    spawn_boom(g, g->x, g->y + LANDER_BODY_H_M);
}

static void dock_station(game_t *g, float ground)
{
    g->phase = PH_STATION;
    g->y = ground; g->vx = g->vy = 0.0f; g->theta = 0.0f; g->throttle = 0.0f; g->rcs = 0.0f;
    g->em_type = EM_NONE; g->em_level = 0.0f; g->spray_t = 0.0f; g->em_eta = -1.0f;   /* 站上設備撲滅火勢並補滿滅火劑 */
    g->agent = AGENT_CHARGES;
    if (g->stn_state == STN_IDLE) { g->stn_state = STN_SERVICING; g->stn_prog = 0.0f; }
}

static void finish_landing(game_t *g, float ground, int emergency)
{
    g->phase = PH_LANDED;
    g->end_t = 0.0f;
    g->y = ground;
    g->vx = g->vy = 0.0f;
    g->throttle = 0.0f;
    g->theta = 0.0f;
    g->em_landing = emergency ? 1 : 0;
    if (emergency) {                                   /* 緊急迫降：分數較低，不計降落台精準度與時間 */
        g->score += 600 + (int32_t)(g->fuel * 2.0f) + (int32_t)g->hull * 100 + (int32_t)g->agent * 20;
        return;
    }
    float off = fabsf(g->x - PAD_CENTER_M);
    int32_t bonus = 1000
                  + (int32_t)(g->fuel * 5.0f)
                  + (int32_t)fmaxf(0.0f, 300.0f - g->time_s) * 2
                  + (int32_t)((1.0f - clampf(off / PAD_HALF_M, 0.0f, 1.0f)) * 200.0f)
                  + (int32_t)g->hull * 100
                  - (int32_t)(g->off_route_s * 10.0f);
    g->score += bonus > 0 ? bonus : 0;
}

/* ======================================================================
 *  緊急狀態：引擎起火
 *   - 火勢隨時間成長（油門越大越快），到 1.0 → 爆炸 (CR_FIRE)
 *   - 電腦端送來 extinguish 指令 → 噴灑 AGENT_SPRAY_S 秒、削減火勢（共 AGENT_CHARGES 劑）
 *   - 起火期間允許「緊急迫降」：不必降在降落台，任何夠平坦的地方都算成功
 * ====================================================================== */
static void update_emergency(game_t *g, const game_input_t *in, float dt)
{
    while (g->em_next < 2 && !g->em_trig_en[g->em_next]) g->em_next++;
    if (g->em_type == EM_NONE && g->em_next < 2 && g->x >= (float)g->em_trig_x[g->em_next]) {
        g->em_type = EM_FIRE;
        g->em_level = FIRE_START_LEVEL;
        g->spray_t = 0.0f;
        g->em_next++;
    }
    if (g->em_type != EM_FIRE) { g->em_eta = -1.0f; return; }

    if (in->extinguish && g->agent > 0 && g->spray_t <= 0.0f) {
        g->agent--;
        g->spray_t = AGENT_SPRAY_S;
    }
    float growth = FIRE_GROWTH_BASE + FIRE_GROWTH_THR * g->throttle;
    g->em_level += growth * dt;
    if (g->spray_t > 0.0f) { g->em_level -= AGENT_RATE * dt; g->spray_t -= dt; }

    if (g->em_level <= 0.0f) {                         /* 撲滅 */
        g->em_level = 0.0f; g->em_type = EM_NONE; g->spray_t = 0.0f; g->em_eta = -1.0f;
        return;
    }
    if (g->em_level >= 1.0f) {                         /* 失控爆炸 */
        g->em_level = 1.0f;
        finish_crash(g, CR_FIRE, 0.0f);
        return;
    }
    g->em_eta = (g->spray_t > 0.0f) ? -1.0f : (1.0f - g->em_level) / growth;
}

/* ======================================================================
 *  主步進
 * ====================================================================== */
void game_step(game_t *g, const game_input_t *in, float dt)
{
    g->in_roll  = in->roll_deg;
    g->in_pitch = in->pitch_deg;

    /* ---- 非飛行狀態 ---- */
    if (g->phase == PH_TITLE) {
        if (in->fire_edge) { plan_emergencies(g); g->phase = PH_FLYING; }
        return;
    }
    if (g->phase == PH_LANDED || g->phase == PH_CRASHED) {
        g->end_t += dt;
        update_entities(g, dt);
        if (g->end_t > 2.0f && in->fire_edge) game_reset(g);
        return;
    }

    if (g->phase == PH_STATION) {                      /* 停靠中繼站：補給燃料、卸下物資，完成後按開火起飛 */
        g->time_s += dt;
        update_entities(g, dt);
        if (g->stn_state == STN_SERVICING) {
            if (g->fuel < 100.0f) { g->fuel += REFUEL_RATE * dt; if (g->fuel > 100.0f) g->fuel = 100.0f; }
            if (g->cargo) {
                g->stn_prog += dt / CARGO_TIME_S;
                if (g->stn_prog >= 1.0f) { g->stn_prog = 1.0f; g->cargo = 0; g->delivered = 1; g->score += CARGO_SCORE; }
            }
            if (g->fuel >= 99.99f && !g->cargo) g->stn_state = STN_DONE;
        }
        if (in->fire_edge && g->stn_state == STN_DONE) {
            g->phase = PH_FLYING;
            g->y = g->stn_h + 0.3f; g->vy = STN_DEPART_VY; g->vx = 0.0f;
        }
        return;
    }

    /* ---- FLYING ---- */
    g->time_s += dt;

    /* 姿態：Roll → 目標傾角，限速追隨 */
    {
        float r = in->roll_deg, a = fabsf(r);
        float tgt = 0.0f;
        if (a > ROLL_DEADZONE_DEG)
            tgt = (r < 0 ? -1.0f : 1.0f) * (a - ROLL_DEADZONE_DEG) * (MAX_TILT_DEG / (ROLL_FULL_DEG - ROLL_DEADZONE_DEG));
        g->theta_target = clampf(tgt, -MAX_TILT_DEG, MAX_TILT_DEG);
        float step = THETA_RATE_DEG_S * dt;
        g->theta += clampf(g->theta_target - g->theta, -step, step);
        if (g->theta < -15.0f) g->facing_left = 1;
        else if (g->theta > 15.0f) g->facing_left = 0;
    }

    /* 起落架 */
    if (in->gear_toggle) {
        if (g->gear_dir > 0 || (g->gear_dir == 0 && g->gear_pos >= 0.999f)) g->gear_dir = -1;
        else g->gear_dir = +1;
    }
    if (g->gear_dir != 0) {
        g->gear_pos += (float)g->gear_dir * dt / GEAR_TIME_S;
        if (g->gear_pos >= 1.0f) { g->gear_pos = 1.0f; g->gear_dir = 0; }
        if (g->gear_pos <= 0.0f) { g->gear_pos = 0.0f; g->gear_dir = 0; }
    }

    /* 推力 / RCS */
    float thr = clampf(in->throttle, 0.0f, 1.0f);
    float rcs = 0.0f;
    {   /* 左右傾：除了傾斜著陸器，也用小角度驅動姿態噴流做水平微調 */
        float r = in->roll_deg, a = fabsf(r);
        if (a > ROLL_DEADZONE_DEG)
            rcs = (r < 0 ? -1.0f : 1.0f) * clampf((a - ROLL_DEADZONE_DEG) / (RCS_ROLL_FULL_DEG - ROLL_DEADZONE_DEG), 0.0f, 1.0f);
    }
    {   /* 前後傾：砲管仰角（前緣朝上 = 向上瞄準），限速追隨 */
        float p = in->pitch_deg, a = fabsf(p), tgt = 0.0f;
        if (a > PITCH_DEADZONE_DEG) {
            float u = clampf((a - PITCH_DEADZONE_DEG) / (PITCH_FULL_DEG - PITCH_DEADZONE_DEG), 0.0f, 1.0f);
            tgt = (p < 0) ? u * GUN_UP_MAX_DEG : -u * GUN_DOWN_MAX_DEG;
        }
        float step = GUN_RATE_DEG_S * dt;
        g->gun_deg += clampf(tgt - g->gun_deg, -step, step);
    }
    if (g->fuel <= 0.0f) { thr = 0.0f; rcs = 0.0f; g->fuel = 0.0f; }
    g->throttle = thr;
    g->rcs = rcs;

    g->wind_v = wind_velocity(g->x, g->time_s);
    float th = g->theta * DEG2RAD;
    float teff = thr * (1.0f - FIRE_THRUST_LOSS * g->em_level);        /* 起火時推力下降 */
    float ax = teff * A_MAIN * sinf(th) + rcs * A_RCS - DRAG_K * (g->vx - g->wind_v);
    float ay = teff * A_MAIN * cosf(th) - GRAVITY - DRAG_K_VERT * g->vy;
    g->vx += ax * dt;  g->vy += ay * dt;
    g->x  += g->vx * dt;  g->y += g->vy * dt;
    g->fuel -= (thr * BURN_MAIN + fabsf(rcs) * BURN_RCS) * dt;

    /* 武器 */
    if (g->fire_cd > 0.0f) g->fire_cd -= dt;
    if (g->muzzle_t > 0.0f) g->muzzle_t -= dt;
    if (in->fire && g->fire_cd <= 0.0f) { fire_bullet(g); g->fire_cd = FIRE_COOLDOWN_S; g->muzzle_t = MUZZLE_FLASH_S; }

    update_entities(g, dt);
    update_emergency(g, in, dt);
    if (g->phase != PH_FLYING) return;

    /* 與敵人 / 障礙碰撞 */
    for (int i = 0; i < ENT_MAX; i++) {
        ent_t *e = &g->ents[i];
        if (!e->alive) continue;
        float dx = g->x - e->x, dy = (g->y + LANDER_BODY_H_M) - e->y, rr = e->r + LANDER_HIT_R_M;
        if (dx * dx + dy * dy <= rr * rr) {
            e->alive = 0;
            spawn_boom(g, e->x, e->y);
            if (g->hull > 0) g->hull--;
            if (g->hull == 0) { finish_crash(g, CR_HULL, 0.0f); return; }
        }
    }

    /* 路線 / 進場 / 降落條件顯示 */
    {
        float ry = game_route_y(g, g->x);
        g->off_route = ROUTE_ENABLED && fabsf(g->y - ry) > ROUTE_CORRIDOR_M;
        if (g->off_route) g->off_route_s += dt;
        uint8_t idx = 0;
        while (idx < g->n_wp - 1 && (float)g->wp_x[idx] < g->x) idx++;
        g->wp_idx = idx;
        g->land_ok = (g->gear_pos >= 0.999f) && (fabsf(g->theta) <= LAND_TILT_MAX_DEG)
                  && (-g->vy <= LAND_VY_MAX) && (fabsf(g->vx) <= LAND_VX_MAX);
    }

    /* 出界 */
    if (g->x < 0.0f || g->x > WORLD_LEN_M || g->y > Y_MAX_M) { finish_crash(g, CR_OOB, 0.0f); return; }

    /* 地面接觸（左腳 / 中 / 右腳取最高地面） */
    {
        float gl = game_ground_h(g, g->x - LANDER_HALF_W_M);
        float gc = game_ground_h(g, g->x);
        float gr = game_ground_h(g, g->x + LANDER_HALF_W_M);
        float hg = fmaxf(gc, fmaxf(gl, gr));
        if (g->y <= hg) {
            float padx0 = PAD_CENTER_M - PAD_HALF_M, padx1 = PAD_CENTER_M + PAD_HALF_M;
            int on_pad = (g->x - LANDER_HALF_W_M >= padx0) && (g->x + LANDER_HALF_W_M <= padx1);
            int on_stn = STATION_ENABLED && (g->x - LANDER_HALF_W_M >= STN_X_M - STN_HALF_M) && (g->x + LANDER_HALF_W_M <= STN_X_M + STN_HALF_M);
            int gear_ok  = g->gear_pos >= 0.999f;
            int tilt_ok  = fabsf(g->theta) <= LAND_TILT_MAX_DEG;
            int speed_ok = (-g->vy <= LAND_VY_MAX) && (fabsf(g->vx) <= LAND_VX_MAX);
            if (on_pad || on_stn) {
                if (!gear_ok)       finish_crash(g, CR_GEAR, hg);
                else if (!tilt_ok)  finish_crash(g, CR_TILT, hg);
                else if (!speed_ok) finish_crash(g, CR_SPEED, hg);
                else if (on_stn)    dock_station(g, hg);
                else                finish_landing(g, hg, 0);
            } else if (g->em_type != EM_NONE) {                      /* 緊急迫降：任何平坦處 */
                float slope = fabsf(gr - gl) / (2.0f * LANDER_HALF_W_M);
                if (!gear_ok)       finish_crash(g, CR_GEAR, hg);
                else if (!tilt_ok)  finish_crash(g, CR_TILT, hg);
                else if (!speed_ok) finish_crash(g, CR_SPEED, hg);
                else if (slope > tanf(EMERG_SLOPE_MAX_DEG * DEG2RAD)) finish_crash(g, CR_TERRAIN, hg);
                else                finish_landing(g, hg, 1);
            } else {
                finish_crash(g, (gear_ok && tilt_ok && speed_ok) ? CR_OFFPAD : CR_TERRAIN, hg);
            }
        }
    }
}
