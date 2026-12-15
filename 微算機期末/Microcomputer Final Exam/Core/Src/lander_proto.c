/**
 * lander_proto.c — 封包打包（STATE / MAP）。格式見 lander_proto.h
 * 一律手動逐位元組寫入，避免 struct padding 與位元組序問題。
 */
#include "lander_proto.h"
#include <math.h>

uint8_t proto_crc8(const uint8_t *p, size_t n)
{
    uint8_t crc = 0;
    while (n--) {
        crc ^= *p++;
        for (int i = 0; i < 8; i++) crc = (uint8_t)((crc & 0x80) ? ((crc << 1) ^ 0x07) : (crc << 1));
    }
    return crc;
}

typedef struct { uint8_t *p; } cur_t;
static void w8 (cur_t *c, uint8_t v)  { *c->p++ = v; }
static void w16(cur_t *c, uint16_t v) { *c->p++ = (uint8_t)v; *c->p++ = (uint8_t)(v >> 8); }
static void w32(cur_t *c, uint32_t v) { w16(c, (uint16_t)v); w16(c, (uint16_t)(v >> 16)); }

static int16_t sat16(float v)
{
    long r = lroundf(v);
    return (int16_t)(r > 32767 ? 32767 : (r < -32768 ? -32768 : r));
}
static int8_t sat8(float v)
{
    long r = lroundf(v);
    return (int8_t)(r > 127 ? 127 : (r < -128 ? -128 : r));
}
static uint8_t u8_from_unit(float v01)   /* 0..1 → 0..255 */
{
    long r = lroundf(v01 * 255.0f);
    return (uint8_t)(r < 0 ? 0 : (r > 255 ? 255 : r));
}

static size_t finish(uint8_t *buf, cur_t *c)
{
    size_t body = (size_t)(c->p - buf) - PROTO_HDR_LEN;
    buf[0] = PROTO_SYNC0; buf[1] = PROTO_SYNC1;
    buf[3] = (uint8_t)body; buf[4] = (uint8_t)(body >> 8);
    *c->p = proto_crc8(buf + 2, 3 + body);    /* type, len, payload */
    c->p++;
    return (size_t)(c->p - buf);
}

size_t proto_pack_state(uint8_t *buf, size_t cap, const game_t *g)
{
    if (cap < PROTO_STATE_MAX) return 0;
    cur_t c = { buf + 2 };
    w8(&c, PROTO_T_STATE);
    c.p += 2;                                   /* len 稍後回填 */

    uint8_t flags = 0;
    if (g->gear_pos >= 0.999f)           flags |= FL_GEAR_DOWN;
    if (g->muzzle_t > 0.0f)              flags |= FL_MUZZLE;
    if (g->fuel <= 0.0f)                 flags |= FL_ENGINE_OUT;
    if (g->off_route)                    flags |= FL_OFF_ROUTE;
    if (g->fuel < 20.0f)                 flags |= FL_LOW_FUEL;
    if (g->facing_left)                  flags |= FL_FACING_LEFT;
    if (fabsf(g->x - PAD_CENTER_M) < 700.0f) flags |= FL_APPROACH;
    if (g->land_ok)                      flags |= FL_LAND_OK;

    float agl = g->y - game_ground_h(g, g->x);
    float sc  = (float)(g->score < 0 ? 0 : (g->score > 65535 ? 65535 : g->score));

    w16(&c, g->frame);
    w8 (&c, (uint8_t)g->phase);
    w8 (&c, (uint8_t)g->crash);
    w8 (&c, flags);
    w8 (&c, g->sys_flags);
    w8 (&c, u8_from_unit(g->gear_pos));
    w8 (&c, u8_from_unit(g->throttle));
    w8 (&c, u8_from_unit(g->fuel / 100.0f));
    w8 (&c, g->hull);
    w32(&c, (uint32_t)(int32_t)lroundf(g->x * 10.0f));
    w32(&c, (uint32_t)(int32_t)lroundf(g->y * 10.0f));
    w16(&c, (uint16_t)sat16(g->vx * 100.0f));
    w16(&c, (uint16_t)sat16(g->vy * 100.0f));
    w16(&c, (uint16_t)sat16(agl * 10.0f));
    w16(&c, (uint16_t)sat16(g->theta * 100.0f));
    w16(&c, (uint16_t)sat16(g->in_roll * 100.0f));
    w16(&c, (uint16_t)sat16(g->in_pitch * 100.0f));
    w8 (&c, (uint8_t)sat8(g->wind_v / 0.2f));
    w8 (&c, (uint8_t)sat8(g->rcs * 100.0f));
    w16(&c, (uint16_t)sc);
    w16(&c, (uint16_t)lroundf(g->time_s * 10.0f));
    w8 (&c, g->wp_idx);

    uint8_t emf = 0;
    if (g->em_type != EM_NONE) emf |= 0x01;
    if (g->spray_t > 0.0f)     emf |= 0x02;
    if (g->em_landing)         emf |= 0x04;
    float eta = g->em_eta;
    w8 (&c, g->em_type);
    w8 (&c, u8_from_unit(g->em_level));
    w8 (&c, g->agent);
    w8 (&c, emf);
    w8 (&c, (g->em_type == EM_NONE || eta < 0.0f) ? 255 : (uint8_t)(eta > 254.0f ? 254 : (int)ceilf(eta)));
    w8 (&c, (uint8_t)(int8_t)lroundf(g->gun_deg));
    w8 (&c, g->stn_state);
    w8 (&c, u8_from_unit(g->stn_prog));
    w8 (&c, (uint8_t)((g->cargo ? 1 : 0) | (g->delivered ? 2 : 0)));
    w8 (&c, 0);

    uint8_t *n_ent_ptr = c.p;
    w8 (&c, 0);
    uint8_t n = 0;

    #define PUT_ENT(K, AUX, X, Y) do { if (n < PKT_ENT_MAX) { \
        w8(&c, (K)); w8(&c, (AUX)); \
        w32(&c, (uint32_t)(int32_t)lroundf((X) * 10.0f)); \
        w32(&c, (uint32_t)(int32_t)lroundf((Y) * 10.0f)); n++; } } while (0)

    for (int i = 0; i < ENT_MAX; i++) {
        const ent_t *e = &g->ents[i];
        if (e->alive && fabsf(e->x - g->x) <= VIEW_RANGE_M) PUT_ENT(e->kind, e->hp, e->x, e->y);
    }
    for (int i = 0; i < BULLET_MAX; i++) {
        const bullet_t *b = &g->bullets[i];
        if (b->alive) {
            float ang = atan2f(b->vy, b->vx) * 57.29578f;           /* -180..180 */
            PUT_ENT(EK_BULLET, (uint8_t)lroundf((ang + 180.0f) * (255.0f / 360.0f)), b->x, b->y);
        }
    }
    for (int i = 0; i < BOOM_MAX; i++) {
        const boom_t *m = &g->booms[i];
        if (m->alive) PUT_ENT(EK_BOOM, (uint8_t)(m->age * 50.0f), m->x, m->y);
    }
    #undef PUT_ENT
    *n_ent_ptr = n;
    return finish(buf, &c);
}

size_t proto_pack_map(uint8_t *buf, size_t cap, const game_t *g)
{
    if (cap < PROTO_MAP_MAX) return 0;
    cur_t c = { buf + 2 };
    w8(&c, PROTO_T_MAP);
    c.p += 2;

    w8 (&c, 1);
    w8 (&c, TERRAIN_PTS);
    w16(&c, TERRAIN_STEP_M);
    w16(&c, (uint16_t)(PAD_CENTER_M - PAD_HALF_M));
    w16(&c, (uint16_t)(PAD_CENTER_M + PAD_HALF_M));
    w16(&c, (uint16_t)WORLD_LEN_M);
    w16(&c, (uint16_t)ROUTE_CORRIDOR_M);
    w8 (&c, g->n_wp);
    w8 (&c, (uint8_t)lroundf(LAND_VY_MAX * 10.0f));
    w8 (&c, (uint8_t)lroundf(LAND_VX_MAX * 10.0f));
    w8 (&c, (uint8_t)lroundf(LAND_TILT_MAX_DEG));
    w8 (&c, HULL_MAX);
    w8 (&c, 0);
    for (int i = 0; i < TERRAIN_PTS; i++) w16(&c, (uint16_t)g->terrain[i]);
    for (int k = 0; k < g->n_wp; k++) { w16(&c, g->wp_x[k]); w16(&c, (uint16_t)g->wp_y[k]); }
    w16(&c, STATION_ENABLED ? (uint16_t)STN_X_M : 0);                /* 尾端：中繼站中心 x（0 = 無）；半寬同降落台 */
    return finish(buf, &c);
}

/* ======================================================================
 *  電腦 → STM32 指令解析
 *  frame: AA 55 | type | len(lo,hi) | payload | crc8(type,len,payload)
 * ====================================================================== */
void proto_rx_init(proto_rx_t *r) { r->st = 0; r->len = 0; r->n = 0; }

int proto_rx_feed(proto_rx_t *r, uint8_t b, proto_cmd_t *out)
{
    switch (r->st) {
    case 0: if (b == PROTO_SYNC0) r->st = 1; break;
    case 1: r->st = (b == PROTO_SYNC1) ? 2 : (b == PROTO_SYNC0 ? 1 : 0); break;
    case 2: r->buf[0] = b; r->st = 3; break;                                   /* type */
    case 3: r->buf[1] = b; r->st = 4; break;                                   /* len lo */
    case 4:
        r->buf[2] = b; r->len = (uint16_t)(r->buf[1] | (b << 8)); r->n = 0;
        if (r->len > 8) { r->st = 0; break; }                                  /* 指令很短，過長視為雜訊 */
        r->st = (r->len == 0) ? 6 : 5;
        break;
    case 5:
        r->buf[3 + r->n++] = b;
        if (r->n >= r->len) r->st = 6;
        break;
    case 6: {
        r->st = 0;
        if (proto_crc8(r->buf, 3u + r->len) != b) { if (b == PROTO_SYNC0) r->st = 1; break; }
        if (r->buf[0] == PROTO_T_CMD && r->len >= 1) {
            out->cmd = r->buf[3];
            out->seq = (r->len >= 2) ? r->buf[4] : 0;
            return 1;
        }
        break; }
    default: r->st = 0; break;
    }
    return 0;
}
