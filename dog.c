/*
 * Procedural, supersampled renderer for Teddy (white curly bichon/poodle mix,
 * apricot muzzle, curled tail, navy houndstooth sweater, light-blue harness).
 * Everything is drawn from shapes + curl noise, then anti-aliased.
 */
#include "dog.h"
#include <math.h>
#include <string.h>

typedef uint32_t u32;

/* ================= 테디 색 (Teddy's colors) ================= */
static const float FUR[3]       = {250, 248, 242};
static const float FUR_SHADE[3] = {170, 168, 186};
static const float APRICOT[3]   = {222, 176, 128};
static const float NOSE[3]      = {34, 26, 28};
static const float TONGUE[3]    = {236, 118, 140};
static const float NAVY[3]      = {26, 34, 88};
static const float HARNESS[3]   = {150, 176, 220};
static const float KNIT[4][3]   = {{240, 216, 60}, {64, 170, 172}, {236, 236, 244}, {54, 96, 206}};
/* ============================================================ */

typedef struct { float x, y; } V2;

typedef struct {
    float leg[4], lift[4];
    float body_dx, body_dy, tilt;
    float head_dx, head_dy, head_tilt;
    float tail;
    int mouth;   /* 0 smile, 1 pant (tongue), 2 bark (open) */
    int eyes;    /* 0 open, 1 closed */
    int kind;    /* 0 stand, 1 sit, 2 lie */
} Pose;

typedef struct { V2 a, b; float r; int far; int show_leg; } Leg;

typedef struct {
    V2 body; float brx, bry, brot;
    V2 head; float hr; V2 top;
    V2 muz; float mrx, mry;
    V2 nose, eye, ear; float erot;
    V2 mouth, tongue;
    Leg legs[4];
    int haunch; V2 hc; float hrx, hry;
    V2 tbase, tcen; float trad, trot;
    float cs, sn, hcs, hsn;
    Pose p;
} Geo;

static float clampf(float v, float a, float b) { return v < a ? a : (v > b ? b : v); }

static float hashf(int x, int y, unsigned s) {
    unsigned h = (unsigned)x * 374761393u + (unsigned)y * 668265263u + s * 2246822519u;
    h = (h ^ (h >> 13)) * 1274126177u;
    h ^= h >> 16;
    return (float)(h & 0xFFFF) / 65535.0f;
}

/* cellular "curl" noise: 0 at curl centers, 1 at curl borders */
static float curl(float x, float y) {
    const float cs = 2.4f;
    int ix = (int)floorf(x / cs), iy = (int)floorf(y / cs);
    float best = 1e9f;
    for (int dy = -1; dy <= 1; dy++)
        for (int dx = -1; dx <= 1; dx++) {
            float fx = (ix + dx + 0.15f + 0.7f * hashf(ix + dx, iy + dy, 11)) * cs;
            float fy = (iy + dy + 0.15f + 0.7f * hashf(ix + dx, iy + dy, 12)) * cs;
            float d = (x - fx) * (x - fx) + (y - fy) * (y - fy);
            if (d < best) best = d;
        }
    return clampf(sqrtf(best) / (cs * 0.72f), 0, 1);
}

static V2 rot(V2 v, float c, float s) { V2 r = {v.x * c - v.y * s, v.x * s + v.y * c}; return r; }
static V2 add(V2 a, V2 b) { V2 r = {a.x + b.x, a.y + b.y}; return r; }
static V2 v2(float x, float y) { V2 r = {x, y}; return r; }

/* fluffy ellipse test; returns 1 if inside and gives normal */
static int ell(float x, float y, V2 c, float rx, float ry, float rotc, float rots,
               float fluff, unsigned seed, float *nx, float *ny, float *q) {
    float dx = x - c.x, dy = y - c.y;
    float u = dx * rotc + dy * rots, v = -dx * rots + dy * rotc;
    float a = u / rx, b = v / ry;
    float d2 = a * a + b * b;
    float lim = (1 + fluff) * (1 + fluff);
    if (d2 > lim) return 0;
    float d = sqrtf(d2);
    if (fluff > 0) {
        float ang = atan2f(b, a);
        float t = 1 + fluff * (0.55f * sinf(ang * 11 + seed) + 0.45f * sinf(ang * 17 + seed * 2.3f));
        if (d > t) return 0;
    } else if (d > 1) return 0;
    if (nx) {
        float inv = d > 1e-4f ? 1.0f / d : 0;
        float lu = a * inv, lv = b * inv;
        *nx = lu * rotc - lv * rots;
        *ny = lu * rots + lv * rotc;
        *q = d;
    }
    return 1;
}

static int capsule(float x, float y, V2 a, V2 b, float r, float *nx, float *ny, float *q) {
    float abx = b.x - a.x, aby = b.y - a.y;
    float t = ((x - a.x) * abx + (y - a.y) * aby) / (abx * abx + aby * aby + 1e-6f);
    t = clampf(t, 0, 1);
    float cx = a.x + abx * t, cy = a.y + aby * t;
    float dx = x - cx, dy = y - cy, d = sqrtf(dx * dx + dy * dy);
    float ang = atan2f(dy, dx);
    float rr = r * (1 + 0.12f * sinf(ang * 7 + t * 9));
    if (d > rr) return 0;
    *nx = d > 1e-4f ? dx / d : 0; *ny = d > 1e-4f ? dy / d : 0; *q = d / rr;
    return 1;
}

static void set(float *o, const float *c, float s) { o[0] = c[0] * s; o[1] = c[1] * s; o[2] = c[2] * s; }
static void mix(float *o, const float *a, const float *b, float t) {
    for (int i = 0; i < 3; i++) o[i] = a[i] + (b[i] - a[i]) * t;
}

/* white curly fur shading */
static void fur(float *o, float x, float y, float nx, float ny, float q, float bright) {
    float lam = clampf(nx * -0.55f + ny * -0.83f, -1, 1);
    float s = 0.62f + 0.38f * (0.5f + 0.5f * lam);
    s -= 0.18f * q * q * (ny > 0 ? 1.0f : 0.4f);
    float c = curl(x, y);
    s *= 1.0f - 0.26f * c * c;
    s *= bright;
    s = clampf(s, 0, 1.05f);
    mix(o, FUR_SHADE, FUR, clampf(s, 0, 1));
    if (s > 1) { o[0] *= s; o[1] *= s; o[2] *= s; }
}

static void build_pose(int idx, Pose *p) {
    memset(p, 0, sizeof(*p));
    const float PI = 3.14159265f;
    if (idx >= DF_WALK && idx < DF_WALK + 8) {
        float ph = (idx - DF_WALK) / 8.0f * 2 * PI, A = 0.42f;
        p->leg[1] = A * sinf(ph);        p->leg[0] = A * sinf(ph + PI);
        p->leg[3] = A * sinf(ph + PI);   p->leg[2] = A * sinf(ph);
        for (int i = 0; i < 4; i++) {
            float ph2 = (i == 1 || i == 2) ? ph : ph + PI;
            p->lift[i] = fmaxf(0, cosf(ph2)) * 2.4f;
        }
        p->body_dy = -fabsf(sinf(ph)) * 0.8f;
        p->head_dy = -fabsf(sinf(ph)) * 0.4f;
        p->tail = 0.22f * sinf(ph * 2);
        p->mouth = 1;
    } else if (idx >= DF_RUN && idx < DF_RUN + 8) {
        float ph = (idx - DF_RUN) / 8.0f * 2 * PI, A = 0.75f;
        p->leg[1] = A * sinf(ph);          p->leg[0] = A * sinf(ph + 0.5f);
        p->leg[3] = A * sinf(ph + PI);     p->leg[2] = A * sinf(ph + PI + 0.5f);
        for (int i = 0; i < 4; i++) p->lift[i] = fmaxf(0, cosf(ph + (i >= 2 ? PI : 0))) * 3.0f;
        p->tilt = 0.09f * sinf(ph);
        p->body_dy = -2.0f * fabsf(sinf(ph)) + 0.5f;
        p->head_dy = 0.6f * sinf(ph);
        p->tail = 0.3f * sinf(ph * 2) - 0.25f;
        p->mouth = 1;
    } else if (idx >= DF_IDLE && idx < DF_IDLE + 4) {
        float ph = (idx - DF_IDLE) / 4.0f * 2 * PI;
        p->body_dy = 0.35f * sinf(ph);
        p->head_dy = 0.3f * sinf(ph);
        p->tail = 0.3f * sinf(ph * 2);
        p->mouth = (idx & 1) ? 1 : 1;
        p->head_tilt = -0.05f;
    } else if (idx == DF_JUMP) {
        p->leg[0] = p->leg[1] = -0.85f; p->leg[2] = p->leg[3] = 0.9f;
        p->lift[2] = p->lift[3] = 2.5f;
        p->tilt = -0.18f; p->body_dy = -1; p->tail = -0.2f; p->mouth = 1; p->head_tilt = -0.1f;
    } else if (idx == DF_FALL) {
        p->leg[0] = -0.25f; p->leg[1] = -0.4f; p->leg[2] = 0.35f; p->leg[3] = 0.2f;
        p->tilt = 0.12f; p->tail = 0.25f; p->mouth = 1; p->head_tilt = 0.08f;
    } else if (idx == DF_SIT || idx == DF_SIT + 1) {
        p->kind = 1; p->tilt = -0.62f; p->tail = (idx & 1) ? 0.25f : -0.1f;
        p->mouth = 1; p->head_dx = 7.5f; p->head_dy = 3.0f; p->head_tilt = 0.12f;
    } else if (idx == DF_LIE || idx == DF_LIE + 1) {
        p->kind = 2; p->eyes = 1; p->body_dy = (idx & 1) ? 0.5f : 0.0f;
        p->head_tilt = 0.12f; p->tail = 0.1f;
    } else { /* bark */
        p->head_tilt = -0.28f; p->head_dy = -1.5f; p->mouth = 2;
        p->body_dy = (idx & 1) ? -0.8f : 0; p->tilt = -0.06f; p->tail = (idx & 1) ? 0.3f : -0.3f;
        p->leg[2] = p->leg[3] = 0.12f; p->leg[0] = p->leg[1] = -0.1f;
    }
}

static void build_geo(const Pose *p, Geo *g) {
    memset(g, 0, sizeof(*g));
    g->p = *p;
    float c = cosf(p->tilt), s = sinf(p->tilt);
    g->cs = c; g->sn = s;
    if (p->kind == 0) { g->body = v2(30 + p->body_dx, 31 + p->body_dy); g->brx = 16; g->bry = 10.5f; }
    else if (p->kind == 1) { g->body = v2(26, 36); g->brx = 13.5f; g->bry = 10.0f; }
    else { g->body = v2(29, 41 + p->body_dy); g->brx = 17; g->bry = 8.5f; }
    g->brot = p->tilt;

    V2 hoff = (p->kind == 2) ? v2(18, -4) : v2(17, -12);
    g->head = add(add(g->body, rot(hoff, c, s)), v2(p->head_dx, p->head_dy));
    g->hr = 10.5f;
    float hc = cosf(p->head_tilt), hs = sinf(p->head_tilt);
    g->hcs = hc; g->hsn = hs;
    g->top = add(g->head, rot(v2(-1.5f, -3.5f), hc, hs));
    g->muz = add(g->head, rot(v2(8.5f, 4.5f), hc, hs)); g->mrx = 6.6f; g->mry = 5.0f;
    g->nose = add(g->head, rot(v2(14.2f, 2.6f), hc, hs));
    g->eye = add(g->head, rot(v2(4.8f, -1.2f), hc, hs));
    g->ear = add(g->head, rot(v2(-3.6f, 4.2f), hc, hs)); g->erot = 0.22f + p->head_tilt;
    g->mouth = add(g->head, rot(v2(10.5f, 8.2f), hc, hs));
    g->tongue = add(g->head, rot(v2(10.2f, 11.2f), hc, hs));

    /* legs: 0 far-back, 1 near-back, 2 far-front, 3 near-front */
    static const float hipx[4] = {-6.5f, -9.5f, 12.0f, 9.0f};
    for (int i = 0; i < 4; i++) {
        Leg *L = &g->legs[i];
        L->far = (i == 0 || i == 2);
        L->r = L->far ? 3.1f : 3.4f;
        L->show_leg = 1;
        V2 hip = add(g->body, rot(v2(hipx[i], 4.5f), c, s));
        if (p->kind == 0) {
            float len = 48.6f - hip.y;
            if (len < 6) len = 6;
            L->a = hip;
            L->b = v2(hip.x + sinf(p->leg[i]) * len, hip.y + cosf(p->leg[i]) * len - p->lift[i]);
        } else if (p->kind == 1) {
            if (i >= 2) { L->a = v2(g->body.x + 10 + (L->far ? 3 : 0), g->body.y + 2);
                          L->b = v2(L->a.x + 1.0f, 48.6f); }
            else { L->show_leg = 0; L->a = L->b = v2(g->body.x + (L->far ? 3.0f : 0.0f), 48.6f); }
        } else {
            if (i >= 2) { L->a = v2(g->body.x + 11 + (L->far ? -2 : 0), 45);
                          L->b = v2(L->a.x + 11, 47.5f + (L->far ? -0.8f : 0)); }
            else { L->show_leg = 0; L->a = L->b = v2(g->body.x - 2 + (L->far ? 3 : 0), 48); }
        }
    }
    if (p->kind == 1) { g->haunch = 1; g->hc = v2(g->body.x - 3, 43); g->hrx = 8.5f; g->hry = 6.5f; }
    if (p->kind == 2) { g->haunch = 1; g->hc = v2(g->body.x - 9, 42.5f); g->hrx = 8.0f; g->hry = 6.0f; }

    g->tbase = add(g->body, rot(v2(-14.5f, -3.5f), c, s));
    g->trad = (p->kind == 2) ? 6.0f : 8.0f;
    g->trot = p->tail + (p->kind == 1 ? -0.9f : 0) + (p->kind == 2 ? -1.4f : 0);
    g->tcen = v2(0, -g->trad);
}

/* returns alpha (0/1) and color */
static int sample(const Geo *g, float x, float y, float *o) {
    const Pose *p = &g->p;
    float nx, ny, q;

    /* --- near legs + paws --- */
    for (int pass = 0; pass < 2; pass++) {
        int i = pass ? 3 : 1;
        const Leg *L = &g->legs[i];
        V2 paw = add(L->b, v2(1.2f, 0.6f));
        if (ell(x, y, paw, 4.3f, 2.9f, 1, 0, 0.10f, 5 + i, &nx, &ny, &q)) {
            fur(o, x, y, nx, ny, q, 0.97f); return 1;
        }
        if (L->show_leg && capsule(x, y, L->a, L->b, L->r, &nx, &ny, &q)) {
            fur(o, x, y, nx, ny, q, 0.98f); return 1;
        }
    }
    if (g->haunch && ell(x, y, g->hc, g->hrx, g->hry, 1, 0, 0.09f, 3, &nx, &ny, &q)) {
        fur(o, x, y, nx, ny, q, 1.0f); return 1;
    }

    /* --- face details --- */
    float hc = g->hcs, hs = g->hsn;
    if (p->mouth == 1 || p->mouth == 2) {
        float try_ = p->mouth == 2 ? 3.0f : 3.8f;
        V2 tc = p->mouth == 2 ? add(g->mouth, rot(v2(-0.5f, 1.2f), hc, hs)) : g->tongue;
        if (ell(x, y, tc, 2.4f, try_, hc, hs, 0, 0, &nx, &ny, &q)) {
            float dx = (x - tc.x) * hc + (y - tc.y) * hs;
            float sh = 0.85f + 0.15f * (-ny);
            if (fabsf(dx) < 0.35f && q < 0.8f) sh *= 0.78f;
            set(o, TONGUE, clampf(sh, 0.6f, 1.05f)); return 1;
        }
    }
    if (p->mouth == 2 && ell(x, y, g->mouth, 3.4f, 2.6f, hc, hs, 0, 0, &nx, &ny, &q)) {
        static const float M[3] = {70, 26, 36};
        set(o, M, 1); if (ny < -0.6f && q > 0.7f) { o[0] = 240; o[1] = 236; o[2] = 230; }
        return 1;
    }
    /* nose */
    if (ell(x, y, g->nose, 2.6f, 2.1f, hc, hs, 0, 0, &nx, &ny, &q)) {
        float hl = clampf(1 - ((x - g->nose.x + 0.8f) * (x - g->nose.x + 0.8f) + (y - g->nose.y + 0.8f) * (y - g->nose.y + 0.8f)) / 0.9f, 0, 1);
        set(o, NOSE, 1);
        o[0] += 90 * hl; o[1] += 86 * hl; o[2] += 92 * hl;
        return 1;
    }
    /* eye */
    if (p->eyes == 0) {
        if (ell(x, y, g->eye, 2.0f, 2.1f, 1, 0, 0, 0, &nx, &ny, &q)) {
            float hx = x - (g->eye.x - 0.6f), hy = y - (g->eye.y - 0.8f);
            if (hx * hx + hy * hy < 0.45f) { o[0] = 250; o[1] = 250; o[2] = 255; }
            else { o[0] = 30 + 20 * (1 - q); o[1] = 20 + 12 * (1 - q); o[2] = 18 + 8 * (1 - q); }
            return 1;
        }
    } else {
        float dx = x - g->eye.x, dy = y - g->eye.y - 0.4f;
        if (fabsf(dx) < 2.1f && fabsf(dy - 0.25f * dx * dx * 0.3f) < 0.45f) { o[0] = 60; o[1] = 46; o[2] = 46; return 1; }
    }
    /* closed mouth smile line */
    if (p->mouth == 0) {
        float dx = x - g->mouth.x, dy = y - g->mouth.y;
        if (dx > -3.2f && dx < 2.2f && fabsf(dy + 0.12f * dx * dx) < 0.45f) { o[0] = 90; o[1] = 60; o[2] = 60; return 1; }
    }

    /* muzzle */
    if (ell(x, y, g->muz, g->mrx, g->mry, hc, hs, 0.07f, 21, &nx, &ny, &q)) {
        fur(o, x, y, nx, ny, q, 1.02f);
        float dx = x - g->mouth.x, dy = y - g->mouth.y;
        float t = clampf(1 - sqrtf(dx * dx + dy * dy) / 5.5f, 0, 1) * 0.75f;
        float nd = sqrtf((x - g->nose.x) * (x - g->nose.x) + (y - g->nose.y) * (y - g->nose.y));
        t = fmaxf(t, clampf(1 - nd / 3.6f, 0, 1) * 0.35f);
        float base[3] = {o[0], o[1], o[2]};
        float ap[3] = {APRICOT[0] * o[0] / 250.0f, APRICOT[1] * o[1] / 248.0f, APRICOT[2] * o[2] / 242.0f};
        mix(o, base, ap, t);
        return 1;
    }
    /* ear */
    if (ell(x, y, g->ear, 4.6f, 7.6f, cosf(g->erot), sinf(g->erot), 0.12f, 31, &nx, &ny, &q)) {
        fur(o, x, y, nx, ny, q, 0.9f);
        return 1;
    }
    /* head + top knot */
    if (ell(x, y, g->head, g->hr, g->hr * 0.95f, 1, 0, 0.09f, 41, &nx, &ny, &q) ||
        ell(x, y, g->top, 8.8f, 7.8f, 1, 0, 0.13f, 43, &nx, &ny, &q)) {
        fur(o, x, y, nx, ny, q, 1.0f);
        /* tear stain under the eye */
        float dx = x - (g->eye.x + 1.2f), dy = y - (g->eye.y + 2.6f);
        float t = clampf(1 - (dx * dx + dy * dy) / 3.5f, 0, 1) * 0.45f;
        float base[3] = {o[0], o[1], o[2]};
        mix(o, base, APRICOT, t);
        return 1;
    }

    /* body (+ sweater + harness) */
    if (ell(x, y, g->body, g->brx, g->bry, g->cs, g->sn, 0.06f, 51, &nx, &ny, &q)) {
        float dx = x - g->body.x, dy = y - g->body.y;
        float u = dx * g->cs + dy * g->sn, v = -dx * g->sn + dy * g->cs;
        float front = g->brx * 0.80f, back = -g->brx * 0.76f;
        int in_sw = (p->kind != 2) ? (u > back && u < front && v < g->bry * 0.62f)
                                   : (u > back + 2 && u < front - 1 && v < g->bry * 0.55f);
        if (u >= front && u < front + 1.8f && v < g->bry * 0.3f && p->kind != 2) {
            float lam = clampf(nx * -0.55f + ny * -0.83f, -1, 1);
            set(o, HARNESS, 0.75f + 0.25f * lam); return 1;
        }
        if (in_sw) {
            float lam = clampf(nx * -0.55f + ny * -0.83f, -1, 1);
            float sh = 0.66f + 0.34f * (0.5f + 0.5f * lam) - 0.15f * q * q;
            if (u > front - 2.6f || u < back + 2.4f || v > g->bry * 0.62f - 1.6f) {
                float rib = ((int)floorf((u + 50) * 1.6f) & 1) ? 0.85f : 1.0f;
                set(o, NAVY, sh * rib * 1.15f);
            } else {
                static const int M[4][4] = {{1,1,0,0},{1,1,1,0},{0,0,1,1},{1,0,1,1}};
                int ix = ((int)floorf((u + 60) * 1.05f)) & 3, iy = ((int)floorf((v + 60) * 1.05f)) & 3;
                int band = ((int)floorf((v + 60) / 3.8f + (u + 60) / 15.0f)) & 3;
                if (M[iy][ix]) set(o, NAVY, sh * 1.1f); else set(o, KNIT[band], sh);
                float kn = 0.92f + 0.08f * hashf((int)floorf(u * 2), (int)floorf(v * 2), 77);
                o[0] *= kn; o[1] *= kn; o[2] *= kn;
            }
            return 1;
        }
        fur(o, x, y, nx, ny, q, 0.98f);
        return 1;
    }

    /* tail (curled arc) */
    {
        float tc = cosf(g->trot), ts = sinf(g->trot);
        float lx = x - g->tbase.x, ly = y - g->tbase.y;
        if (lx * lx + ly * ly < 22 * 22) {
            for (int k = 0; k <= 26; k++) {
                float t = k / 26.0f;
                float ang = 1.5708f + t * 4.2f;          /* 90deg -> ~330deg */
                float r = g->trad * (1.0f - 0.18f * t);
                V2 pt = v2(g->tcen.x + cosf(ang) * r, g->tcen.y + g->trad + sinf(ang) * r - g->trad);
                pt = rot(v2(pt.x, pt.y), tc, ts);
                float rr = 3.7f - 1.2f * t;
                float ddx = lx - pt.x, ddy = ly - pt.y;
                float ang2 = atan2f(ddy, ddx);
                rr *= 1 + 0.18f * sinf(ang2 * 6 + k);
                if (ddx * ddx + ddy * ddy < rr * rr) {
                    float d = sqrtf(ddx * ddx + ddy * ddy);
                    fur(o, x, y, ddx / (d + 1e-4f), ddy / (d + 1e-4f), d / rr, 0.97f);
                    return 1;
                }
            }
        }
    }

    /* far legs */
    for (int pass = 0; pass < 2; pass++) {
        int i = pass ? 2 : 0;
        const Leg *L = &g->legs[i];
        V2 paw = add(L->b, v2(1.2f, 0.6f));
        if (ell(x, y, paw, 4.0f, 2.7f, 1, 0, 0.10f, 7 + i, &nx, &ny, &q)) {
            fur(o, x, y, nx, ny, q, 0.80f); return 1;
        }
        if (L->show_leg && capsule(x, y, L->a, L->b, L->r, &nx, &ny, &q)) {
            fur(o, x, y, nx, ny, q, 0.80f); return 1;
        }
    }
    return 0;
}

void dog_render_frame(int idx, u32 *out, int w, int h, float scale) {
    Pose p; Geo g;
    build_pose(idx, &p);
    build_geo(&p, &g);
    const int SS = 2;
    static float acc[4];
    for (int py = 0; py < h; py++)
        for (int px = 0; px < w; px++) {
            acc[0] = acc[1] = acc[2] = acc[3] = 0;
            for (int sy = 0; sy < SS; sy++)
                for (int sx = 0; sx < SS; sx++) {
                    float ux = (px + (sx + 0.5f) / SS) / scale;
                    float uy = (py + (sy + 0.5f) / SS) / scale;
                    float o[3];
                    if (sample(&g, ux, uy, o)) {
                        acc[0] += o[0]; acc[1] += o[1]; acc[2] += o[2]; acc[3] += 1;
                    }
                }
            u32 c = 0;
            if (acc[3] > 0) {
                float inv = 1.0f / acc[3];
                int r = (int)clampf(acc[0] * inv, 0, 255), gg = (int)clampf(acc[1] * inv, 0, 255);
                int b = (int)clampf(acc[2] * inv, 0, 255), a = (int)(acc[3] * 255 / (SS * SS));
                c = ((u32)a << 24) | ((u32)b << 16) | ((u32)gg << 8) | (u32)r;
            }
            out[py * w + px] = c;
        }
    /* soft dark outline for readability against bright neon */
    static u32 tmp[256 * 256];
    if (w * h > 256 * 256) return;
    memcpy(tmp, out, sizeof(u32) * w * h);
    for (int py = 0; py < h; py++)
        for (int px = 0; px < w; px++) {
            if ((tmp[py * w + px] >> 24) > 100) continue;
            int n = 0;
            for (int dy = -1; dy <= 1; dy++)
                for (int dx = -1; dx <= 1; dx++) {
                    int xx = px + dx, yy = py + dy;
                    if (xx < 0 || yy < 0 || xx >= w || yy >= h) continue;
                    if ((tmp[yy * w + xx] >> 24) > 160) n++;
                }
            if (n) {
                u32 a0 = tmp[py * w + px] >> 24;
                u32 a = a0 + (u32)(n > 3 ? 150 : 90);
                if (a > 255) a = 255;
                out[py * w + px] = (a << 24) | (0x34u << 16) | (0x26u << 8) | 0x2Au;
            }
        }
}
