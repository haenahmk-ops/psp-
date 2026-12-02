/*
 * TEDDY: NEON CITY STROLL
 * A light, casual, Stray-inspired side-scrolling exploration game for PSP.
 * Teddy explores a rainy neon city at night: hop across rooftops, bark at
 * friendly robots, knock stuff off ledges, nap in cozy boxes, find bones.
 * Platform-independent; software rendered into a 32-bit framebuffer.
 */
#include "game.h"
#include "dog.h"
#include <math.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

typedef uint32_t u32;
typedef uint8_t u8;

#define RGB(r, g, b) (0xFF000000u | ((u32)(b) << 16) | ((u32)(g) << 8) | (u32)(r))
#define RGBA(r, g, b, a) (((u32)(a) << 24) | ((u32)(b) << 16) | ((u32)(g) << 8) | (u32)(r))
#define CR(c) ((int)((c) & 255))
#define CG(c) ((int)(((c) >> 8) & 255))
#define CB(c) ((int)(((c) >> 16) & 255))
#define CA(c) ((int)((c) >> 24))

/* ===================== 게임 설정 (game settings) ===================== */
#define NUM_BONES     30
#define NUM_KNOCK     24
#define NUM_ROBOTS    8
#define NUM_NAPS      5
/* ==================================================================== */

#define TS 16
#define LW 320
#define LH 36
#define GROUND 31
#define WORLD_W (LW * TS)
#define WORLD_H (LH * TS)

enum { BG_AIR, BG_FACADE, BG_WIN_LIT, BG_WIN_DARK, BG_DOOR, BG_PIPE, BG_COUNT };
enum { FG_NONE, FG_ROOF, FG_LEDGE, FG_AC, FG_AWNING, FG_GROUND, FG_DIRT, FG_CRATE, FG_PLANK, FG_COUNT };
enum { C_NONE, C_ONEWAY, C_SOLID };
static const u8 FG_COLL[FG_COUNT] = { C_NONE, C_ONEWAY, C_ONEWAY, C_ONEWAY, C_ONEWAY, C_SOLID, C_SOLID, C_SOLID, C_ONEWAY };

enum { ST_TITLE, ST_PLAY, ST_STATS, ST_PAUSE };

/* ------------------------------------------------------------ RNG */
static u32 rng_state = 1;
static u32 rnd(void) {
    u32 x = rng_state;
    x ^= x << 13; x ^= x >> 17; x ^= x << 5;
    return rng_state = x ? x : 0x1234567u;
}
static int rr(int n) { return n <= 0 ? 0 : (int)(rnd() % (u32)n); }
static float rf(void) { return (float)(rnd() & 0xFFFFFF) / 16777216.0f; }
static int clampi(int v, int a, int b) { return v < a ? a : (v > b ? b : v); }
static float clampf(float v, float a, float b) { return v < a ? a : (v > b ? b : v); }

/* ------------------------------------------------------------ data */
static u8 bgt[LH][LW], fgt[LH][LW], sty[LH][LW], var_[LH][LW];
static u32 tex_bg[BG_COUNT][4][4][TS * TS];
static u32 tex_fg[FG_COUNT][4][TS * TS];

#define FAR_W 1024
#define FAR_H 190
#define MID_W 1024
#define MID_H 230
static u32 far_layer[FAR_W * FAR_H];
static u32 mid_layer[MID_W * MID_H];
static u32 sky_row[SCREEN_H + 64];

static u32 dog_frames[DF_COUNT][DOG_W * DOG_H];
#define BIG_S 2.6f
#define BIG_W 166
#define BIG_H 136
static u32 dog_big[BIG_W * BIG_H];

typedef struct { int x0, x1, top, style; } Bld;
static Bld blds[48];
static int nblds = 0;

typedef struct { float x, y; int alive; } Bone;
typedef struct { float x, y, vx, vy; int state, kind, rot; } Knock;  /* state 0 rest, 1 fall, 2 down */
typedef struct { float x, y; int dir, x0, x1, timer, met, emote, emote_kind, line, tint; } Robot;
typedef struct { float x, y; int done; } Nap;
typedef struct { int x, y, w, h; u32 *pix; int flick; } Sign;
#define MAX_SIGNS 64
#define SIGN_POOL (MAX_SIGNS * 120 * 40)

static Bone bones[NUM_BONES];
static Knock knocks[NUM_KNOCK];
static Robot robots[NUM_ROBOTS];
static Nap naps[NUM_NAPS];
static Sign signs[MAX_SIGNS];
static int nsigns = 0;
static u32 sign_pool[SIGN_POOL];
static int sign_pool_used = 0;
static int lamps[32];
static int nlamps = 0;

typedef struct { float x, y, sp; int len; } Drop;
static Drop rain[160];

static struct {
    float x, y, vx, vy;
    int face, ground, coyote, jbuf, drop;
    int bark, nap, nap_spot, idle;
    float animf;
} T;

static int state = ST_TITLE;
static u32 frame = 0, play_frames = 0, prev_buttons = 0;
static int got_bones = 0, got_knock = 0, got_robots = 0, got_naps = 0;
static float camx = 0, camy = 0;
static int icx = 0, icy = 0;
static char toast[64];
static int toast_t = 0, hint_t = 0, win_t = 0, all_done_shown = 0;

/* ------------------------------------------------------------ drawing */
static u32 *fb;
static int fbs;

static inline void pset(int x, int y, u32 c) {
    if ((unsigned)x < SCREEN_W && (unsigned)y < SCREEN_H) fb[y * fbs + x] = c;
}
static inline void padd(int x, int y, int r, int g, int b) {
    if ((unsigned)x >= SCREEN_W || (unsigned)y >= SCREEN_H) return;
    u32 *p = &fb[y * fbs + x], v = *p;
    int nr = CR(v) + r, ng = CG(v) + g, nb = CB(v) + b;
    *p = RGB(nr > 255 ? 255 : nr, ng > 255 ? 255 : ng, nb > 255 ? 255 : nb);
}
static inline void pblend(int x, int y, u32 c, int a) {
    if ((unsigned)x >= SCREEN_W || (unsigned)y >= SCREEN_H) return;
    u32 *p = &fb[y * fbs + x], v = *p;
    int ia = 255 - a;
    *p = RGB((CR(c) * a + CR(v) * ia) >> 8, (CG(c) * a + CG(v) * ia) >> 8, (CB(c) * a + CB(v) * ia) >> 8);
}
static void fill_rect(int x, int y, int w, int h, u32 c) {
    int x0 = x < 0 ? 0 : x, y0 = y < 0 ? 0 : y;
    int x1 = x + w > SCREEN_W ? SCREEN_W : x + w, y1 = y + h > SCREEN_H ? SCREEN_H : y + h;
    for (int j = y0; j < y1; j++) { u32 *row = fb + j * fbs; for (int i = x0; i < x1; i++) row[i] = c; }
}
static void blend_rect(int x, int y, int w, int h, u32 c, int a) {
    int x0 = x < 0 ? 0 : x, y0 = y < 0 ? 0 : y;
    int x1 = x + w > SCREEN_W ? SCREEN_W : x + w, y1 = y + h > SCREEN_H ? SCREEN_H : y + h;
    for (int j = y0; j < y1; j++) for (int i = x0; i < x1; i++) pblend(i, j, c, a);
}
static void add_rect(int x, int y, int w, int h, int r, int g, int b) {
    int x0 = x < 0 ? 0 : x, y0 = y < 0 ? 0 : y;
    int x1 = x + w > SCREEN_W ? SCREEN_W : x + w, y1 = y + h > SCREEN_H ? SCREEN_H : y + h;
    for (int j = y0; j < y1; j++) for (int i = x0; i < x1; i++) padd(i, j, r, g, b);
}
static void darken(int x, int y, int w, int h) {
    int x0 = x < 0 ? 0 : x, y0 = y < 0 ? 0 : y;
    int x1 = x + w > SCREEN_W ? SCREEN_W : x + w, y1 = y + h > SCREEN_H ? SCREEN_H : y + h;
    for (int j = y0; j < y1; j++) {
        u32 *row = fb + j * fbs;
        for (int i = x0; i < x1; i++) row[i] = ((row[i] >> 1) & 0x007F7F7Fu) | 0xFF000000u;
    }
}
static void frame_rect(int x, int y, int w, int h, u32 c) {
    fill_rect(x, y, w, 1, c); fill_rect(x, y + h - 1, w, 1, c);
    fill_rect(x, y, 1, h, c); fill_rect(x + w - 1, y, 1, h, c);
}
static void glow_circle(int cx, int cy, int rad, int r, int g, int b) {
    for (int j = -rad; j <= rad; j++) {
        int y = cy + j;
        if ((unsigned)y >= SCREEN_H) continue;
        for (int i = -rad; i <= rad; i++) {
            int d2 = i * i + j * j;
            if (d2 > rad * rad) continue;
            float t = 1.0f - (float)d2 / (rad * rad);
            t = t * t;
            padd(cx + i, y, (int)(r * t), (int)(g * t), (int)(b * t));
        }
    }
}
static void fill_circle(int cx, int cy, int r, u32 c) {
    for (int j = -r; j <= r; j++) for (int i = -r; i <= r; i++) if (i * i + j * j <= r * r) pset(cx + i, cy + j, c);
}
static void panel(int x, int y, int w, int h, u32 border) {
    blend_rect(x, y, w, h, RGB(12, 8, 24), 200);
    frame_rect(x, y, w, h, border);
}

/* RGBA sprite blit with alpha, optional horizontal flip */
static void blit_rgba(const u32 *src, int w, int h, int x, int y, int flip) {
    for (int j = 0; j < h; j++) {
        int yy = y + j;
        if ((unsigned)yy >= SCREEN_H) continue;
        const u32 *s = src + j * w;
        u32 *d = fb + yy * fbs;
        for (int i = 0; i < w; i++) {
            int xx = x + i;
            if ((unsigned)xx >= SCREEN_W) continue;
            u32 c = s[flip ? (w - 1 - i) : i];
            int a = CA(c);
            if (a == 0) continue;
            if (a >= 250) d[xx] = c | 0xFF000000u;
            else {
                u32 v = d[xx]; int ia = 255 - a;
                d[xx] = RGB((CR(c) * a + CR(v) * ia) >> 8, (CG(c) * a + CG(v) * ia) >> 8, (CB(c) * a + CB(v) * ia) >> 8);
            }
        }
    }
}

/* ------------------------------------------------------------ font 5x7 */
static const u8 *glyph(char c) {
    static const u8 F[][5] = {
        {0x7C,0x12,0x11,0x12,0x7C},{0x7F,0x49,0x49,0x49,0x36},{0x3E,0x41,0x41,0x41,0x22},
        {0x7F,0x41,0x41,0x22,0x1C},{0x7F,0x49,0x49,0x49,0x41},{0x7F,0x09,0x09,0x09,0x01},
        {0x3E,0x41,0x49,0x49,0x7A},{0x7F,0x08,0x08,0x08,0x7F},{0x00,0x41,0x7F,0x41,0x00},
        {0x20,0x40,0x41,0x3F,0x01},{0x7F,0x08,0x14,0x22,0x41},{0x7F,0x40,0x40,0x40,0x40},
        {0x7F,0x02,0x0C,0x02,0x7F},{0x7F,0x04,0x08,0x10,0x7F},{0x3E,0x41,0x41,0x41,0x3E},
        {0x7F,0x09,0x09,0x09,0x06},{0x3E,0x41,0x51,0x21,0x5E},{0x7F,0x09,0x19,0x29,0x46},
        {0x46,0x49,0x49,0x49,0x31},{0x01,0x01,0x7F,0x01,0x01},{0x3F,0x40,0x40,0x40,0x3F},
        {0x1F,0x20,0x40,0x20,0x1F},{0x3F,0x40,0x38,0x40,0x3F},{0x63,0x14,0x08,0x14,0x63},
        {0x07,0x08,0x70,0x08,0x07},{0x61,0x51,0x49,0x45,0x43},
    };
    static const u8 D[][5] = {
        {0x3E,0x51,0x49,0x45,0x3E},{0x00,0x42,0x7F,0x40,0x00},{0x42,0x61,0x51,0x49,0x46},
        {0x21,0x41,0x45,0x4B,0x31},{0x18,0x14,0x12,0x7F,0x10},{0x27,0x45,0x45,0x45,0x39},
        {0x3C,0x4A,0x49,0x49,0x30},{0x01,0x71,0x09,0x05,0x03},{0x36,0x49,0x49,0x49,0x36},
        {0x06,0x49,0x49,0x29,0x1E},
    };
    static const u8 P[][5] = {
        {0x00,0x00,0x5F,0x00,0x00},{0x20,0x10,0x08,0x04,0x02},{0x00,0x36,0x36,0x00,0x00},
        {0x00,0x60,0x60,0x00,0x00},{0x02,0x01,0x51,0x09,0x06},{0x08,0x08,0x08,0x08,0x08},
        {0x00,0x00,0x07,0x00,0x00},{0x00,0x50,0x30,0x00,0x00},{0x08,0x08,0x3E,0x08,0x08},
        {0x23,0x13,0x08,0x64,0x62},{0x0C,0x1E,0x3C,0x1E,0x0C},{0,0,0,0,0},
    };
    if (c >= 'a' && c <= 'z') c -= 32;
    if (c >= 'A' && c <= 'Z') return F[c - 'A'];
    if (c >= '0' && c <= '9') return D[c - '0'];
    switch (c) {
    case '!': return P[0]; case '/': return P[1]; case ':': return P[2]; case '.': return P[3];
    case '?': return P[4]; case '-': return P[5]; case '\'': return P[6]; case ',': return P[7];
    case '+': return P[8]; case '%': return P[9]; case '@': return P[10]; /* '@' = heart */
    default: return P[11];
    }
}
static void draw_char(char c, int x, int y, int s, u32 col) {
    const u8 *g = glyph(c);
    for (int cx = 0; cx < 5; cx++)
        for (int cy = 0; cy < 7; cy++)
            if (g[cx] & (1 << cy)) { if (s == 1) pset(x + cx, y + cy, col); else fill_rect(x + cx * s, y + cy * s, s, s, col); }
}
static int text_w(const char *t, int s) { return (int)strlen(t) * 6 * s - s; }
static void draw_text(const char *t, int x, int y, int s, u32 col) { for (; *t; t++, x += 6 * s) draw_char(*t, x, y, s, col); }
static void text_sh(const char *t, int x, int y, int s, u32 col) {
    draw_text(t, x + 1, y + 1, s, RGB(10, 6, 20)); draw_text(t, x, y, s, col);
}
static void text_c(const char *t, int y, int s, u32 col) { text_sh(t, (SCREEN_W - text_w(t, s)) / 2, y, s, col); }
/* neon glow text (additive halo) */
static void neon_text(const char *t, int x, int y, int s, u32 col) {
    int r = CR(col) / 7, g = CG(col) / 7, b = CB(col) / 7;
    int gr = s + 3;
    for (const char *p = t; *p; p++, x += 6 * s) {
        const u8 *gl = glyph(*p);
        for (int cx = 0; cx < 5; cx++)
            for (int cy = 0; cy < 7; cy++)
                if (gl[cx] & (1 << cy)) add_rect(x + cx * s - gr, y + cy * s - gr, s + gr * 2, s + gr * 2, r, g, b);
    }
    x -= (int)strlen(t) * 6 * s;
    u32 core = RGB(clampi(CR(col) + 90, 0, 255), clampi(CG(col) + 90, 0, 255), clampi(CB(col) + 90, 0, 255));
    draw_text(t, x, y, s, core);
}

/* ------------------------------------------------------------ textures */
static void tput(u32 *b, int x, int y, u32 c) { if ((unsigned)x < TS && (unsigned)y < TS) b[y * TS + x] = c; }
static u32 shade(u32 c, float s) {
    return RGB(clampi((int)(CR(c) * s), 0, 255), clampi((int)(CG(c) * s), 0, 255), clampi((int)(CB(c) * s), 0, 255));
}
static const u32 STYLE_BASE[4] = { RGB(92, 46, 52), RGB(66, 70, 90), RGB(36, 74, 84), RGB(70, 50, 96) };

static void paint_facade(u32 *b, int st, int v) {
    u32 base = STYLE_BASE[st];
    rng_state = 900 + st * 77 + v * 13;
    for (int y = 0; y < TS; y++)
        for (int x = 0; x < TS; x++) {
            float n = 0.92f + 0.12f * rf();
            u32 c = shade(base, n);
            if (st == 0) { /* bricks */
                int row = y / 4, off = (row & 1) * 4;
                if (y % 4 == 3 || (x + off) % 8 == 7) c = shade(base, 0.72f);
            } else if (st == 1) { if (y == 15 || x == 15) c = shade(base, 0.75f); }
            else if (st == 2) { if (x % 8 == 7) c = shade(base, 0.7f); if (y == 0) c = shade(base, 1.15f); }
            else { if ((x + y) % 16 == 0) c = shade(base, 0.8f); if (y % 8 == 7) c = shade(base, 0.78f); }
            b[y * TS + x] = c;
        }
}
static void paint_window(u32 *b, int st, int v, int lit) {
    static const u32 LIT[4] = { RGB(255, 196, 112), RGB(132, 212, 255), RGB(255, 150, 206), RGB(255, 226, 150) };
    paint_facade(b, st, v);
    for (int y = 1; y < 14; y++) for (int x = 2; x < 14; x++) tput(b, x, y, RGB(28, 24, 34));
    for (int y = 2; y < 13; y++)
        for (int x = 3; x < 13; x++) {
            u32 c;
            if (lit) {
                float t = 0.75f + 0.25f * (float)(13 - y) / 11.0f;
                c = shade(LIT[v], t);
                if (y >= 9 && (x == 5 || x == 6) && v != 2) c = shade(LIT[v], 0.45f);    /* plant/silhouette */
                if (y < 4 && v == 1) c = shade(LIT[v], 0.7f);                              /* blinds */
            } else {
                c = RGB(18, 22, 40);
                if (x - y == 4 || x - y == 5) c = RGB(44, 50, 78);
            }
            tput(b, x, y, c);
        }
    for (int y = 2; y < 13; y++) tput(b, 7, y, RGB(28, 24, 34));
    for (int x = 1; x < 15; x++) tput(b, x, 14, RGB(120, 118, 130));
}
static void paint_door(u32 *b, int st, int v) {
    paint_facade(b, st, 0);
    for (int y = 0; y < TS; y++)
        for (int x = 2; x < 14; x++) {
            u32 c = RGB(30, 22, 30);
            if (v == 1 && y < 4) c = (y < 2) ? RGB(255, 210, 120) : RGB(60, 40, 40);  /* lit transom */
            if (x == 2 || x == 13) c = RGB(50, 44, 56);
            if (v == 0 && x == 11 && y == 7) c = RGB(230, 200, 90);
            tput(b, x, y, c);
        }
}
static void paint_pipe(u32 *b) {
    for (int i = 0; i < TS * TS; i++) b[i] = 0;
    for (int y = 0; y < TS; y++)
        for (int x = 5; x < 11; x++) {
            float s = 0.55f + 0.08f * (x - 5) - (x > 8 ? 0.25f : 0);
            if (x == 6) s = 0.95f;
            u32 c = shade(RGB(110, 116, 130), s);
            if (y == 0 || y == 1) c = shade(RGB(110, 116, 130), 0.5f);
            tput(b, x, y, c);
        }
}

static void paint_fg(int t, int v, u32 *b) {
    for (int i = 0; i < TS * TS; i++) b[i] = 0;
    rng_state = 4000 + t * 31 + v * 7;
    switch (t) {
    case FG_ROOF:
        for (int y = 0; y < 5; y++) for (int x = 0; x < TS; x++) {
            u32 c = (y == 0) ? RGB(150, 150, 168) : (y < 3 ? RGB(106, 106, 124) : RGB(54, 52, 66));
            if (y == 1 && rr(5) == 0) c = RGB(90, 90, 110);
            tput(b, x, y, c);
        }
        if (v == 1) { /* antenna base / vent */
            for (int y = 0; y < 0; y++) (void)y;
        }
        break;
    case FG_LEDGE:
        for (int x = 0; x < TS; x++) { tput(b, x, 0, RGB(170, 172, 186)); tput(b, x, 1, RGB(120, 122, 140)); tput(b, x, 2, RGB(70, 70, 88)); }
        for (int y = 3; y < 12; y++) for (int x = 1; x < TS; x += 3) tput(b, x, y, RGB(80, 82, 100));
        for (int x = 0; x < TS; x++) tput(b, x, 11, RGB(96, 98, 116));
        break;
    case FG_AC:
        for (int y = 0; y < 11; y++)
            for (int x = 1; x < 15; x++) {
                u32 c = RGB(176, 180, 192);
                if (y == 0) c = RGB(214, 216, 226);
                if (y >= 9) c = RGB(120, 124, 140);
                if (x == 1 || x == 14) c = RGB(130, 134, 150);
                int dx = x - 8, dy = y - 5;
                if (dx * dx + dy * dy <= 13) c = ((dx + dy) & 1) ? RGB(60, 62, 76) : RGB(96, 100, 116);
                tput(b, x, y, c);
            }
        for (int y = 11; y < 14; y++) { tput(b, 3, y, RGB(80, 80, 96)); tput(b, 12, y, RGB(80, 80, 96)); }
        break;
    case FG_AWNING: {
        u32 c1 = (v & 1) ? RGB(220, 64, 92) : RGB(40, 170, 170), c2 = RGB(236, 230, 220);
        for (int y = 0; y < 9; y++)
            for (int x = 0; x < TS; x++) {
                u32 c = ((x / 4) & 1) ? c2 : c1;
                c = shade(c, 1.0f - y * 0.06f);
                if (y == 8 && (x % 4 == 1 || x % 4 == 2)) continue;
                tput(b, x, y, c);
            }
        for (int x = 0; x < TS; x++) tput(b, x, 0, RGB(250, 246, 240));
        break; }
    case FG_GROUND:
        for (int y = 0; y < TS; y++)
            for (int x = 0; x < TS; x++) {
                u32 c;
                if (y < 2) c = RGB(132, 130, 146);
                else if (y < 4) c = RGB(92, 90, 104);
                else if (y == 4) c = RGB(40, 38, 50);
                else c = shade(RGB(44, 42, 54), 0.85f + 0.25f * rf());
                tput(b, x, y, c);
            }
        if (v == 3) { /* puddle with neon reflections */
            for (int y = 6; y < 13; y++)
                for (int x = 0; x < TS; x++) {
                    u32 c = RGB(26, 30, 60);
                    if ((x + y * 3) % 11 == 0) c = RGB(220, 90, 170);
                    else if ((x * 2 + y) % 13 == 0) c = RGB(80, 200, 220);
                    tput(b, x, y, c);
                }
        } else if (v == 2) { tput(b, 6, 9, RGB(200, 190, 90)); tput(b, 7, 9, RGB(200, 190, 90)); }
        break;
    case FG_DIRT:
        for (int y = 0; y < TS; y++) for (int x = 0; x < TS; x++) tput(b, x, y, shade(RGB(30, 28, 38), 0.85f + 0.2f * rf()));
        break;
    case FG_CRATE:
        for (int y = 0; y < TS; y++)
            for (int x = 0; x < TS; x++) {
                u32 c = shade(RGB(150, 104, 62), 0.88f + 0.12f * rf());
                if (x == 0 || y == 0 || x == 15 || y == 15) c = RGB(86, 56, 34);
                else if (x == y || x == 15 - y) c = RGB(112, 74, 44);
                else if (y == 1) c = RGB(190, 140, 90);
                tput(b, x, y, c);
            }
        break;
    case FG_PLANK:
        for (int y = 0; y < 4; y++) for (int x = 0; x < TS; x++) {
            u32 c = (y == 0) ? RGB(176, 130, 82) : RGB(124, 86, 52);
            if (x % 8 == 7) c = RGB(80, 54, 34);
            tput(b, x, y, c);
        }
        break;
    }
}

static void build_textures(void) {
    for (int st = 0; st < 4; st++)
        for (int v = 0; v < 4; v++) {
            paint_facade(tex_bg[BG_FACADE][st][v], st, v);
            paint_window(tex_bg[BG_WIN_LIT][st][v], st, v, 1);
            paint_window(tex_bg[BG_WIN_DARK][st][v], st, v, 0);
            paint_door(tex_bg[BG_DOOR][st][v], st, v & 1);
            paint_pipe(tex_bg[BG_PIPE][st][v]);
        }
    for (int t = 1; t < FG_COUNT; t++) for (int v = 0; v < 4; v++) paint_fg(t, v, tex_fg[t][v]);
}

/* ------------------------------------------------------------ background layers */
static void build_layers(void) {
    for (int y = 0; y < SCREEN_H + 64; y++) {
        float t = (float)y / (SCREEN_H + 64);
        float r, g, b;
        if (t < 0.6f) { float k = t / 0.6f; r = 10 + 34 * k; g = 8 + 12 * k; b = 30 + 44 * k; }
        else { float k = (t - 0.6f) / 0.4f; r = 44 + 90 * k; g = 20 + 26 * k; b = 74 + 46 * k; }
        sky_row[y] = RGB((int)r, (int)g, (int)b);
    }
    memset(far_layer, 0, sizeof(far_layer));
    rng_state = 31337;
    for (int x = 0; x < FAR_W;) {
        int w = 18 + rr(40), h = 50 + rr(130);
        u32 col = RGB(28 + rr(8), 22 + rr(6), 52 + rr(12));
        for (int i = 0; i < w && x + i < FAR_W; i++)
            for (int j = FAR_H - h; j < FAR_H; j++) {
                u32 c = col;
                int lx = i, ly = j - (FAR_H - h);
                if (lx % 4 == 1 && ly % 5 == 2 && ly > 3 && (rnd() % 100) < 22)
                    c = (rnd() & 1) ? RGB(150, 120, 80) : RGB(80, 120, 150);
                far_layer[j * FAR_W + x + i] = c;
            }
        if (rr(3) == 0) { int ax = x + w / 2; for (int j = FAR_H - h - 14; j < FAR_H - h; j++) if (ax < FAR_W && j >= 0) far_layer[j * FAR_W + ax] = col; }
        x += w + rr(6);
    }
    memset(mid_layer, 0, sizeof(mid_layer));
    static const u32 NEON[5] = { RGB(255, 60, 160), RGB(60, 230, 240), RGB(250, 220, 70), RGB(150, 90, 255), RGB(90, 250, 140) };
    for (int x = 0; x < MID_W;) {
        int w = 40 + rr(70), h = 70 + rr(150);
        u32 col = RGB(40 + rr(10), 30 + rr(8), 64 + rr(14));
        int neon = rr(3) == 0 ? rr(5) : -1;
        for (int i = 0; i < w && x + i < MID_W; i++)
            for (int j = MID_H - h; j < MID_H; j++) {
                int lx = i, ly = j - (MID_H - h);
                u32 c = col;
                if (i == 0 || i == w - 1) c = shade(col, 0.8f);
                if (lx % 6 >= 2 && lx % 6 <= 4 && ly % 8 >= 3 && ly % 8 <= 6 && ly > 6 && lx > 2 && lx < w - 3) {
                    unsigned hsh = (unsigned)((x + lx / 6) * 7919 + (ly / 8) * 104729);
                    hsh ^= hsh >> 7;
                    c = (hsh % 100) < 30 ? ((hsh & 1) ? RGB(200, 160, 100) : RGB(110, 170, 200)) : RGB(26, 22, 44);
                }
                if (neon >= 0 && (ly == 3 || ly == 4) && lx > 2 && lx < w - 3) c = NEON[neon];
                mid_layer[j * MID_W + x + i] = c;
            }
        x += w + 4 + rr(14);
    }
    for (int i = 0; i < 160; i++) {
        rain[i].x = rf() * SCREEN_W; rain[i].y = rf() * SCREEN_H;
        rain[i].sp = 5 + rf() * 4; rain[i].len = 5 + rr(6);
    }
}

/* ------------------------------------------------------------ signs */
static const char *SIGN_TEXT[] = { "RAMEN", "BAR", "HOTEL", "24H", "NOODLES", "DOG CAFE", "ARCADE", "SUSHI",
    "OPEN", "KARAOKE", "BONE BAR", "PET SHOP", "LAUNDRY", "DINER", "TEDDY", "NEON", "TEA", "ROBOTS", "BOOKS", "PIZZA" };
static const u32 SIGN_COL[6] = { RGB(255, 60, 160), RGB(60, 230, 240), RGB(250, 210, 60), RGB(160, 100, 255), RGB(80, 250, 140), RGB(255, 110, 60) };

/* Sign pixel encoding: alpha 255 opaque, alpha 1 additive glow (rgb added), 0 transparent */
static void make_sign(int wx, int wy, const char *txt, u32 col, int vertical) {
    if (nsigns >= MAX_SIGNS) return;
    int len = (int)strlen(txt);
    int bw = vertical ? 14 : len * 6 + 9;
    int bh = vertical ? len * 9 + 6 : 15;
    int pad = 5, w = bw + pad * 2, h = bh + pad * 2;
    if (sign_pool_used + w * h > SIGN_POOL) return;
    u32 *pix = sign_pool + sign_pool_used;
    sign_pool_used += w * h;
    memset(pix, 0, sizeof(u32) * w * h);
    int r = CR(col), g = CG(col), b = CB(col);
    /* glow */
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            int dx = x < pad ? pad - x : (x >= pad + bw ? x - (pad + bw - 1) : 0);
            int dy = y < pad ? pad - y : (y >= pad + bh ? y - (pad + bh - 1) : 0);
            int d = dx > dy ? dx : dy;
            if (d == 0) continue;
            float t = 1.0f - d / (float)(pad + 1);
            t = t * t * 0.45f;
            pix[y * w + x] = RGBA((int)(r * t), (int)(g * t), (int)(b * t), 1);
        }
    /* body */
    for (int y = 0; y < bh; y++)
        for (int x = 0; x < bw; x++) {
            u32 c = RGB(22, 14, 30);
            if (x < 2 || y < 2 || x >= bw - 2 || y >= bh - 2) c = RGB(clampi(r + 60, 0, 255), clampi(g + 60, 0, 255), clampi(b + 60, 0, 255));
            pix[(y + pad) * w + x + pad] = c;
        }
    /* text: draw glyphs directly into buffer */
    for (int i = 0; i < len; i++) {
        const u8 *gl = glyph(txt[i]);
        int ox = vertical ? pad + 4 : pad + 5 + i * 6, oy = vertical ? pad + 4 + i * 9 : pad + 4;
        for (int cx = 0; cx < 5; cx++)
            for (int cy = 0; cy < 7; cy++)
                if (gl[cx] & (1 << cy)) pix[(oy + cy) * w + ox + cx] = RGB(clampi(r + 110, 0, 255), clampi(g + 110, 0, 255), clampi(b + 110, 0, 255));
    }
    Sign *s = &signs[nsigns++];
    s->x = wx - pad; s->y = wy - pad; s->w = w; s->h = h; s->pix = pix; s->flick = rr(4) == 0;
}

/* ------------------------------------------------------------ level */
static int coll(int tx, int ty) {
    if (tx < 0 || tx >= LW) return C_SOLID;
    if (ty < 0) return C_NONE;
    if (ty >= LH) return C_SOLID;
    return FG_COLL[fgt[ty][tx]];
}
static int walk_top(int tx, int ty) { /* standable surface at tile (tx,ty) */
    if (tx < 0 || tx >= LW || ty <= 0 || ty >= LH) return 0;
    return FG_COLL[fgt[ty][tx]] != C_NONE && FG_COLL[fgt[ty - 1][tx]] != C_SOLID && fgt[ty - 1][tx] == FG_NONE;
}

static void gen_level(u32 seed) {
    rng_state = seed * 2654435761u + 99;
    memset(bgt, 0, sizeof(bgt)); memset(fgt, 0, sizeof(fgt));
    memset(sty, 0, sizeof(sty)); memset(var_, 0, sizeof(var_));
    nblds = 0; nsigns = 0; sign_pool_used = 0; nlamps = 0;
    for (int x = 0; x < LW; x++) {
        fgt[GROUND][x] = FG_GROUND;
        var_[GROUND][x] = (u8)(rr(100) < 12 ? 3 : rr(3));
        for (int y = GROUND + 1; y < LH; y++) { fgt[y][x] = FG_DIRT; var_[y][x] = (u8)rr(4); }
    }
    int x = 8, prev_top = -1, prev_end = -1;
    while (x < LW - 10 && nblds < 48) {
        int w = 9 + rr(12);
        if (x + w > LW - 4) w = LW - 4 - x;
        if (w < 6) break;
        int h = 5 + rr(17);
        if (h > GROUND - 5) h = GROUND - 5;
        int top = GROUND - h, st = rr(4);
        for (int yy = top; yy < GROUND; yy++)
            for (int xx = x; xx < x + w; xx++) {
                int lx = xx - x, ly = yy - top;
                int t = BG_FACADE;
                if (lx % 3 == 1 && ly % 3 == 2 && lx < w - 1 && yy < GROUND - 2)
                    t = rr(100) < 48 ? BG_WIN_LIT : BG_WIN_DARK;
                bgt[yy][xx] = (u8)t; sty[yy][xx] = (u8)st; var_[yy][xx] = (u8)rr(4);
            }
        int dx = x + 1 + rr(w - 2);
        bgt[GROUND - 1][dx] = BG_DOOR; var_[GROUND - 1][dx] = 0;
        bgt[GROUND - 2][dx] = BG_DOOR; var_[GROUND - 2][dx] = 1;
        for (int xx = x; xx < x + w; xx++) { fgt[top][xx] = FG_ROOF; var_[top][xx] = (u8)rr(4); }

        /* climbable ledges, evenly spaced (<= 3 tiles apart) */
        int H = GROUND - top, n = (H + 2) / 3;
        int plx = x + rr(w - 3);
        for (int k = 1; k < n; k++) {
            int r = GROUND - (int)((float)k * H / n + 0.5f);
            if (r <= top + 1) break;
            int lw = 2 + rr(3);
            int lx = clampi(plx + rr(5) - 2, x, x + w - lw);
            int type = (k == 1 && rr(100) < 60) ? FG_AWNING : (rr(2) ? FG_LEDGE : FG_AC);
            if (type == FG_AC) lw = 2;
            u8 av = (u8)rr(2);
            for (int i = 0; i < lw && lx + i < x + w; i++) { fgt[r][lx + i] = (u8)type; var_[r][lx + i] = av; }
            plx = lx;
        }
        /* neon signs */
        int ns = 1 + rr(2);
        for (int s = 0; s < ns; s++) {
            const char *txt = SIGN_TEXT[rr(20)];
            int vertical = rr(3) == 0 && H > 8;
            int len = (int)strlen(txt);
            int sw = vertical ? 14 : len * 6 + 9, sh = vertical ? len * 9 + 6 : 15;
            if (sw > (w - 1) * TS) continue;
            int sx = x * TS + 6 + rr(w * TS - sw - 12 + 1);
            int miny = (top + 2) * TS, maxy = (GROUND - 1) * TS - sh - 20;
            if (maxy <= miny) continue;
            int sy = miny + rr(maxy - miny);
            make_sign(sx, sy, txt, SIGN_COL[rr(6)], vertical);
        }
        /* plank bridge between roofs of similar height */
        if (prev_top >= 0 && x - prev_end <= 5 && x - prev_end > 0 && (top - prev_top <= 2 && prev_top - top <= 2) && rr(100) < 70) {
            int row = top > prev_top ? top : prev_top;
            for (int xx = prev_end; xx < x; xx++) fgt[row][xx] = FG_PLANK;
        }
        Bld *bd = &blds[nblds++];
        bd->x0 = x; bd->x1 = x + w; bd->top = top; bd->style = st;

        int gap = 2 + rr(5);
        int gx = x + w;
        if (gap >= 3 && rr(100) < 70) {
            int cx = gx + 1 + rr(gap - 2);
            fgt[GROUND - 1][cx] = FG_CRATE;
            if (rr(100) < 40) fgt[GROUND - 2][cx] = FG_CRATE;
        }
        if (rr(100) < 55) {
            int px = gx + gap - 1, ph = 4 + rr(10);
            for (int yy = GROUND - 1; yy > GROUND - 1 - ph && yy > 0; yy--) if (bgt[yy][px] == BG_AIR) bgt[yy][px] = BG_PIPE;
        }
        prev_top = top; prev_end = x + w;
        x += w + gap;
    }
    for (int lx = 14; lx < LW - 4; lx += 18 + rr(10)) if (nlamps < 32) lamps[nlamps++] = lx * TS + 8;
}

/* ------------------------------------------------------------ objects */
typedef struct { short x, y; } Spot;
static Spot spots[LW * LH / 2];
static int nspots = 0;

static void collect_spots(void) {
    nspots = 0;
    for (int y = 1; y < LH; y++)
        for (int x = 2; x < LW - 2; x++)
            if (walk_top(x, y) && nspots < (int)(sizeof(spots) / sizeof(spots[0]))) { spots[nspots].x = (short)x; spots[nspots].y = (short)y; nspots++; }
}

static void place_objects(void) {
    collect_spots();
    /* bones */
    int placed = 0, tries = 0, minsep = 9;
    while (placed < NUM_BONES) {
        if (++tries > 3000) { tries = 0; if (minsep > 2) minsep--; }
        Spot s = spots[rr(nspots)];
        if (s.x < 14) continue;
        int elevated = s.y < GROUND;
        if (!elevated && rr(100) < 65) continue;
        int ok = 1;
        for (int i = 0; i < placed && ok; i++) {
            int dx = (int)(bones[i].x / TS) - s.x, dy = (int)(bones[i].y / TS) - s.y;
            if (dx * dx + dy * dy < minsep * minsep) ok = 0;
        }
        if (!ok) continue;
        bones[placed].x = s.x * TS + 8.0f; bones[placed].y = s.y * TS - 7.0f; bones[placed].alive = 1;
        placed++;
    }
    /* knockable things on edges of ledges and roofs */
    placed = 0; tries = 0;
    while (placed < NUM_KNOCK && tries < 40000) {
        tries++;
        Spot s = spots[rr(nspots)];
        if (s.y >= GROUND || s.x < 12) continue;
        int edge = 0;
        if (!walk_top(s.x - 1, s.y) && coll(s.x - 1, s.y) == C_NONE) edge = -1;
        else if (!walk_top(s.x + 1, s.y) && coll(s.x + 1, s.y) == C_NONE) edge = 1;
        if (!edge) continue;
        int ok = 1;
        for (int i = 0; i < placed && ok; i++)
            if (fabsf(knocks[i].x - (s.x * TS + 8)) < 48 && fabsf(knocks[i].y - s.y * TS) < 32) ok = 0;
        if (!ok) continue;
        Knock *k = &knocks[placed++];
        k->x = s.x * TS + 8.0f + edge * 3; k->y = (float)(s.y * TS);
        k->vx = k->vy = 0; k->state = 0; k->kind = rr(3); k->rot = 0;
    }
    while (placed < NUM_KNOCK) { knocks[placed].state = 2; knocks[placed].x = -100; knocks[placed].y = -100; placed++; }
    /* nap boxes on roofs of different buildings */
    int nb = 0;
    for (int a = 0; a < 200 && nb < NUM_NAPS; a++) {
        int bi = 1 + (nb * (nblds - 1)) / NUM_NAPS + rr((nblds - 1) / NUM_NAPS + 1);
        if (bi >= nblds) bi = nblds - 1;
        Bld *b = &blds[bi];
        if (b->x1 - b->x0 < 6) continue;
        int dup = 0;
        for (int i = 0; i < nb; i++) if ((int)naps[i].x / TS >= b->x0 && (int)naps[i].x / TS < b->x1) dup = 1;
        if (dup) continue;
        int tx = b->x0 + 2 + rr(b->x1 - b->x0 - 4);
        naps[nb].x = tx * TS + 8.0f; naps[nb].y = (float)(b->top * TS); naps[nb].done = 0;
        nb++;
    }
    while (nb < NUM_NAPS) { naps[nb].x = (20 + nb * 50) * TS; naps[nb].y = GROUND * TS; naps[nb].done = 0; nb++; }
    /* robots: mostly on the street, a couple on roofs */
    for (int i = 0; i < NUM_ROBOTS; i++) {
        Robot *r = &robots[i];
        memset(r, 0, sizeof(*r));
        if (i < 6 || nblds < 3) {
            int tx = 24 + i * (LW - 40) / 6 + rr(12);
            r->x = tx * TS + 8.0f; r->y = (float)(GROUND * TS);
            r->x0 = (int)r->x - 50 - rr(40); r->x1 = (int)r->x + 50 + rr(40);
        } else {
            Bld *b = &blds[2 + rr(nblds - 3)];
            r->x = (b->x0 + b->x1) * TS / 2.0f; r->y = (float)(b->top * TS);
            r->x0 = b->x0 * TS + 12; r->x1 = b->x1 * TS - 12;
        }
        r->dir = rr(2) ? 1 : -1; r->timer = rr(120); r->tint = rr(3);
    }
}

/* ------------------------------------------------------------ init */
static void set_toast(const char *m) { strncpy(toast, m, sizeof(toast) - 1); toast[sizeof(toast) - 1] = 0; toast_t = 170; }

static void reset_teddy(void) {
    memset(&T, 0, sizeof(T));
    T.x = 4 * TS; T.y = (float)(GROUND * TS); T.face = 1; T.ground = 1; T.nap_spot = -1;
}

void game_init(u32 seed) {
    for (int i = 0; i < DF_COUNT; i++) dog_render_frame(i, dog_frames[i], DOG_W, DOG_H, 1.0f);
    dog_render_frame(DF_SIT, dog_big, BIG_W, BIG_H, BIG_S);
    build_textures();
    build_layers();
    gen_level(seed);
    place_objects();
    reset_teddy();
    state = ST_TITLE;
    got_bones = got_knock = got_robots = got_naps = 0;
    frame = play_frames = 0;
    camx = 0; camy = (float)(WORLD_H - SCREEN_H);
}

/* ------------------------------------------------------------ physics */
#define HW 11.0f
#define HH 24.0f

static void teddy_move_x(float dx) {
    float nx = T.x + dx;
    int r0 = (int)floorf((T.y - HH) / TS), r1 = (int)floorf((T.y - 1) / TS);
    if (dx > 0) {
        int tx = (int)floorf((nx + HW) / TS);
        for (int r = r0; r <= r1; r++) if (coll(tx, r) == C_SOLID) { nx = tx * TS - HW - 0.01f; T.vx = 0; break; }
    } else if (dx < 0) {
        int tx = (int)floorf((nx - HW) / TS);
        for (int r = r0; r <= r1; r++) if (coll(tx, r) == C_SOLID) { nx = (tx + 1) * TS + HW + 0.01f; T.vx = 0; break; }
    }
    T.x = nx;
}

/* sweep feet from y to ny looking for a surface; returns landing y or -1 */
static float land_check(float x, float hw, float y, float ny, int allow_oneway) {
    int r0 = (int)floorf(y / TS), r1 = (int)floorf(ny / TS);
    int c0 = (int)floorf((x - hw) / TS), c1 = (int)floorf((x + hw) / TS);
    for (int r = r0; r <= r1; r++) {
        float top = (float)(r * TS);
        if (top < y - 0.01f || top > ny) continue;
        for (int c = c0; c <= c1; c++) {
            int k = coll(c, r);
            if (k == C_SOLID || (k == C_ONEWAY && allow_oneway)) return top;
        }
    }
    return -1;
}

static void teddy_move_y(void) {
    float ny = T.y + T.vy;
    if (T.vy >= 0) {
        float l = land_check(T.x, HW - 1, T.y, ny, T.drop == 0);
        if (l >= 0) { T.y = l; T.vy = 0; T.ground = 1; return; }
        T.y = ny; T.ground = 0;
    } else {
        int r = (int)floorf((ny - HH) / TS);
        int c0 = (int)floorf((T.x - HW + 1) / TS), c1 = (int)floorf((T.x + HW - 1) / TS);
        for (int c = c0; c <= c1; c++)
            if (coll(c, r) == C_SOLID) { ny = (r + 1) * TS + HH; T.vy = 0; break; }
        T.y = ny; T.ground = 0;
    }
}

static int nearest_bone(float *dx_out, float *dy_out) {
    int best = -1; float bd = 1e30f;
    for (int i = 0; i < NUM_BONES; i++) {
        if (!bones[i].alive) continue;
        float dx = bones[i].x - T.x, dy = bones[i].y - T.y, d = dx * dx + dy * dy;
        if (d < bd) { bd = d; best = i; if (dx_out) *dx_out = dx; if (dy_out) *dy_out = dy; }
    }
    return best;
}

static const char *ROBOT_LINES[] = {
    "HELLO, LITTLE CLOUD!", "WHO IS A GOOD BOY? YOU!", "NICE SWEATER, FRIEND.", "BEEP BOOP. PAT PAT.",
    "I HAVE NOT SEEN A DOG IN 100 YEARS!", "THE RAIN NEVER STOPS HERE.", "WOOF? WOOF! DID I SAY IT RIGHT?",
    "YOU ARE VERY FLUFFY.", "BZZT. CUTENESS OVERLOAD.", "TRY KNOCKING THINGS OFF LEDGES. IT'S TRADITION.",
};
#define N_LINES 10
static char robot_say[NUM_ROBOTS][48];

static void robot_greet(Robot *r, int idx, int pet) {
    r->emote = 170; r->emote_kind = pet ? 2 : 1;
    if (!r->met) {
        r->met = 1; got_robots++;
        char b[48]; snprintf(b, sizeof(b), "NEW ROBOT FRIEND!  %d/%d", got_robots, NUM_ROBOTS); set_toast(b);
    }
    float dx, dy;
    if (pet) snprintf(robot_say[idx], 48, "BZZT! THANK YOU! @");
    else if (rr(100) < 45 && nearest_bone(&dx, &dy) >= 0) {
        const char *v = dy < -40 ? "UP HIGH" : (dy > 40 ? "DOWN LOW" : "NEARBY");
        snprintf(robot_say[idx], 48, "I SAW A BONE %s TO THE %s!", v, dx < 0 ? "LEFT" : "RIGHT");
    } else snprintf(robot_say[idx], 48, "%s", ROBOT_LINES[rr(N_LINES)]);
}

static void update_play(const Input *in, u32 pressed) {
    float mx = 0;
    if (in->buttons & BTN_LEFT) mx -= 1;
    if (in->buttons & BTN_RIGHT) mx += 1;
    if (in->ax > 40 || in->ax < -40) mx += in->ax / 100.0f;
    mx = clampf(mx, -1, 1);
    int down = (in->buttons & BTN_DOWN) || in->ay > 70;
    int any_input = (mx != 0) || (pressed & (BTN_CROSS | BTN_SQUARE | BTN_TRIANGLE)) || (in->buttons & BTN_UP);

    /* napping */
    if (T.nap > 0) {
        if (any_input && T.nap > 20) { T.nap = 0; T.idle = 0; }
        else {
            T.nap++;
            if (T.nap == 150 && T.nap_spot >= 0 && !naps[T.nap_spot].done) {
                naps[T.nap_spot].done = 1; got_naps++;
                char b[48]; snprintf(b, sizeof(b), "COZY NAP...  %d/%d", got_naps, NUM_NAPS); set_toast(b);
            }
            goto world;
        }
    }

    {
        int run = (in->buttons & BTN_CIRCLE) != 0;
        float maxsp = run ? 3.1f : 1.8f;
        float target = mx * maxsp;
        float acc = T.ground ? 0.32f : 0.2f;
        if (T.vx < target) T.vx = fminf(T.vx + acc, target);
        else if (T.vx > target) T.vx = fmaxf(T.vx - acc, target);
        if (mx > 0.1f) T.face = 1; else if (mx < -0.1f) T.face = -1;

        if (T.ground) T.coyote = 7; else if (T.coyote > 0) T.coyote--;
        if (pressed & BTN_CROSS) T.jbuf = 7; else if (T.jbuf > 0) T.jbuf--;
        if (T.drop > 0) T.drop--;
        if (T.jbuf > 0 && T.coyote > 0) {
            int on_oneway = T.ground && land_check(T.x, HW - 1, T.y, T.y + 1, 0) < 0;
            if (down && on_oneway) { T.drop = 12; T.y += 2; T.ground = 0; }
            else { T.vy = -7.1f; T.ground = 0; }
            T.jbuf = 0; T.coyote = 0;
        }
        if (!(in->buttons & BTN_CROSS) && T.vy < -2.4f) T.vy = -2.4f;
        T.vy += 0.38f;
        if (T.vy > 7.5f) T.vy = 7.5f;
        teddy_move_x(T.vx);
        teddy_move_y();
        if (T.y > WORLD_H) { T.x = 4 * TS; T.y = GROUND * TS; T.vy = 0; }

        if ((pressed & BTN_SQUARE) && T.bark <= 0) {
            T.bark = 36;
            for (int i = 0; i < NUM_ROBOTS; i++) {
                float dx = robots[i].x - T.x, dy = robots[i].y - T.y;
                if (dx * dx + dy * dy < 120 * 120) robot_greet(&robots[i], i, 0);
            }
        }
        if (T.bark > 0) T.bark--;

        if (pressed & BTN_TRIANGLE) {
            int done = 0;
            for (int i = 0; i < NUM_NAPS && !done; i++)
                if (fabsf(naps[i].x - T.x) < 22 && fabsf(naps[i].y - T.y) < 6 && T.ground) {
                    T.nap = 1; T.nap_spot = i; T.vx = 0; T.x = naps[i].x; done = 1;
                }
            for (int i = 0; i < NUM_ROBOTS && !done; i++)
                if (fabsf(robots[i].x - T.x) < 30 && fabsf(robots[i].y - T.y) < 12) { robot_greet(&robots[i], i, 1); done = 1; }
        }

        if (any_input || fabsf(T.vx) > 0.1f || !T.ground) T.idle = 0; else T.idle++;
        T.animf += fabsf(T.vx) * 0.11f;
    }

world:
    /* bones */
    for (int i = 0; i < NUM_BONES; i++) {
        if (!bones[i].alive) continue;
        float dx = bones[i].x - T.x, dy = bones[i].y - (T.y - 12);
        if (dx * dx + dy * dy < 18 * 18) {
            bones[i].alive = 0; got_bones++;
            char b[48]; snprintf(b, sizeof(b), "BONE FOUND!  %d/%d", got_bones, NUM_BONES); set_toast(b);
            if (got_bones == NUM_BONES) win_t = 360;
        }
    }
    /* knockables */
    for (int i = 0; i < NUM_KNOCK; i++) {
        Knock *k = &knocks[i];
        if (k->state == 0) {
            if (fabsf(k->x - T.x) < HW + 4 && k->y > T.y - HH - 4 && k->y < T.y + 4 && T.nap == 0) {
                k->state = 1;
                k->vx = (T.vx != 0 ? (T.vx > 0 ? 1.0f : -1.0f) : (float)T.face) * 1.8f;
                k->vy = -2.2f;
            }
        } else if (k->state == 1) {
            k->vy += 0.32f; if (k->vy > 7) k->vy = 7;
            k->x += k->vx; k->rot += k->vx > 0 ? 1 : -1;
            float ny = k->y + k->vy;
            float l = k->vy > 0 ? land_check(k->x, 2, k->y + 0.5f, ny, 1) : -1;
            if (l >= 0) {
                k->y = l; k->state = 2; got_knock++;
                char b[48]; snprintf(b, sizeof(b), "CLATTER! KNOCKED OVER  %d/%d", got_knock, NUM_KNOCK); set_toast(b);
            } else k->y = ny;
            if (k->y > WORLD_H) { k->state = 2; k->y = (float)(GROUND * TS); got_knock++; }
        }
    }
    /* robots */
    for (int i = 0; i < NUM_ROBOTS; i++) {
        Robot *r = &robots[i];
        if (r->emote > 0) { r->emote--; r->dir = (T.x > r->x) ? 1 : -1; continue; }
        if (--r->timer <= 0) { r->timer = 60 + rr(160); if (rr(3) == 0) r->dir = -r->dir; }
        if (r->timer > 50) {
            r->x += r->dir * 0.5f;
            if (r->x < r->x0) { r->x = (float)r->x0; r->dir = 1; }
            if (r->x > r->x1) { r->x = (float)r->x1; r->dir = -1; }
        }
    }
    if (toast_t > 0) toast_t--;
    if (hint_t > 0) hint_t--;
    if (win_t > 0) win_t--;
    if (!all_done_shown && got_bones == NUM_BONES && got_knock == NUM_KNOCK && got_robots == NUM_ROBOTS && got_naps == NUM_NAPS) {
        all_done_shown = 1; set_toast("100% COMPLETE! BEST DOG IN NEON CITY!");
    }
    play_frames++;
}

void game_update(const Input *in) {
    u32 pressed = in->buttons & ~prev_buttons;
    prev_buttons = in->buttons;
    frame++;
    for (int i = 0; i < 160; i++) {
        rain[i].y += rain[i].sp; rain[i].x -= rain[i].sp * 0.22f;
        if (rain[i].y > SCREEN_H) { rain[i].y -= SCREEN_H + 10; rain[i].x = rf() * (SCREEN_W + 60); }
        if (rain[i].x < -10) rain[i].x += SCREEN_W + 20;
    }
    switch (state) {
    case ST_TITLE:
        if (pressed & (BTN_START | BTN_CROSS)) { state = ST_PLAY; hint_t = 600; set_toast("EXPLORE THE NEON CITY. FIND 30 BONES!"); }
        break;
    case ST_PLAY:
        if (pressed & BTN_START) { state = ST_PAUSE; break; }
        if (pressed & BTN_SELECT) { state = ST_STATS; break; }
        update_play(in, pressed);
        break;
    case ST_STATS:
        if (pressed & (BTN_SELECT | BTN_START | BTN_CIRCLE | BTN_CROSS)) state = ST_PLAY;
        break;
    case ST_PAUSE:
        if (pressed & (BTN_START | BTN_CIRCLE | BTN_CROSS)) state = ST_PLAY;
        break;
    }
}

/* ------------------------------------------------------------ render */
static void update_camera(float tx, float ty, int snap) {
    float gx = tx - SCREEN_W / 2 + T.face * 50, gy = ty - SCREEN_H * 0.68f;
    if (snap) { camx = gx; camy = gy; }
    else { camx += (gx - camx) * 0.09f; camy += (gy - camy) * 0.12f; }
    camx = clampf(camx, 0, WORLD_W - SCREEN_W);
    camy = clampf(camy, 0, WORLD_H - SCREEN_H);
    icx = (int)camx; icy = (int)camy;
}

static void render_background(void) {
    int maxy = WORLD_H - SCREEN_H;
    int sky_off = (int)((maxy - icy) * 0.12f);
    for (int y = 0; y < SCREEN_H; y++) {
        u32 c = sky_row[clampi(y + 40 - sky_off / 2, 0, SCREEN_H + 63)];
        u32 *row = fb + y * fbs;
        for (int x = 0; x < SCREEN_W; x++) row[x] = c;
    }
    /* moon */
    { int mx = 380 - (icx / 40) % 60, my = 40 + sky_off / 3; glow_circle(mx, my, 34, 40, 30, 60); fill_circle(mx, my, 11, RGB(236, 226, 240)); fill_circle(mx + 4, my - 3, 9, RGB(220, 210, 230)); }
    /* far */
    int fy = 52 + (int)((maxy - icy) * 0.25f), fx = (int)(icx * 0.2f);
    for (int j = 0; j < FAR_H; j++) {
        int y = fy + j; if ((unsigned)y >= SCREEN_H) continue;
        u32 *row = fb + y * fbs; const u32 *src = far_layer + j * FAR_W;
        for (int x = 0; x < SCREEN_W; x++) { u32 c = src[(x + fx) & (FAR_W - 1)]; if (c) row[x] = c; }
    }
    for (int y = fy + FAR_H; y < SCREEN_H; y++) if (y >= 0) { u32 *row = fb + y * fbs; for (int x = 0; x < SCREEN_W; x++) row[x] = RGB(28, 22, 52); }
    /* haze */
    for (int y = fy + FAR_H - 40; y < fy + FAR_H + 10; y++) {
        if ((unsigned)y >= SCREEN_H) continue;
        int k = 40 - abs(y - (fy + FAR_H - 15));
        if (k <= 0) continue;
        for (int x = 0; x < SCREEN_W; x++) padd(x, y, k / 3, k / 8, k / 3);
    }
    /* mid */
    int my = 40 + (int)((maxy - icy) * 0.5f), mxo = (int)(icx * 0.45f);
    for (int j = 0; j < MID_H; j++) {
        int y = my + j; if ((unsigned)y >= SCREEN_H) continue;
        u32 *row = fb + y * fbs; const u32 *src = mid_layer + j * MID_W;
        for (int x = 0; x < SCREEN_W; x++) { u32 c = src[(x + mxo) & (MID_W - 1)]; if (c) row[x] = c; }
    }
    for (int y = my + MID_H; y < SCREEN_H; y++) if (y >= 0) { u32 *row = fb + y * fbs; for (int x = 0; x < SCREEN_W; x++) row[x] = RGB(36, 28, 58); }
}

static void blit_tile(const u32 *src, int x, int y, int alpha) {
    int i0 = x < 0 ? -x : 0, j0 = y < 0 ? -y : 0;
    int i1 = x + TS > SCREEN_W ? SCREEN_W - x : TS, j1 = y + TS > SCREEN_H ? SCREEN_H - y : TS;
    for (int j = j0; j < j1; j++) {
        u32 *d = fb + (y + j) * fbs + x;
        const u32 *s = src + j * TS;
        if (alpha) { for (int i = i0; i < i1; i++) if (s[i]) d[i] = s[i]; }
        else for (int i = i0; i < i1; i++) d[i] = s[i];
    }
}

static void render_tiles(int fg_pass) {
    int tx0 = icx / TS, ty0 = icy / TS, ox = -(icx % TS), oy = -(icy % TS);
    for (int j = 0; j <= SCREEN_H / TS + 1; j++) {
        int ty = ty0 + j; if (ty >= LH) break;
        for (int i = 0; i <= SCREEN_W / TS + 1; i++) {
            int tx = tx0 + i; if (tx >= LW) break;
            if (fg_pass) {
                int t = fgt[ty][tx];
                if (t) blit_tile(tex_fg[t][var_[ty][tx] & 3], ox + i * TS, oy + j * TS, 1);
            } else {
                int t = bgt[ty][tx];
                if (t) blit_tile(tex_bg[t][sty[ty][tx]][var_[ty][tx] & 3], ox + i * TS, oy + j * TS, t == BG_PIPE);
            }
        }
    }
}

static void render_signs(void) {
    for (int i = 0; i < nsigns; i++) {
        Sign *s = &signs[i];
        int sx = s->x - icx, sy = s->y - icy;
        if (sx > SCREEN_W || sy > SCREEN_H || sx + s->w < 0 || sy + s->h < 0) continue;
        int off = s->flick && ((frame / 7 + i * 13) % 37 < 3);
        for (int j = 0; j < s->h; j++) {
            int y = sy + j; if ((unsigned)y >= SCREEN_H) continue;
            for (int k = 0; k < s->w; k++) {
                int x = sx + k; if ((unsigned)x >= SCREEN_W) continue;
                u32 c = s->pix[j * s->w + k];
                int a = CA(c);
                if (a == 255) fb[y * fbs + x] = off ? shade(c, 0.35f) : c;
                else if (a == 1 && !off) padd(x, y, CR(c), CG(c), CB(c));
            }
        }
    }
}

static void render_lamps(int glow) {
    for (int i = 0; i < nlamps; i++) {
        int sx = lamps[i] - icx, base = GROUND * TS - icy, top = base - 88;
        if (sx < -80 || sx > SCREEN_W + 80) continue;
        if (!glow) {
            fill_rect(sx - 1, top, 3, base - top, RGB(40, 40, 52));
            fill_rect(sx - 1, top, 14, 3, RGB(40, 40, 52));
            fill_rect(sx + 8, top + 2, 8, 3, RGB(255, 236, 180));
        } else {
            glow_circle(sx + 12, top + 4, 26, 70, 56, 30);
            /* light cone */
            for (int y = top + 5; y < base; y++) {
                float t = (float)(y - top) / (base - top);
                int half = (int)(4 + t * 30);
                int k = (int)(26 * (1.0f - t * 0.6f));
                for (int x = sx + 12 - half; x <= sx + 12 + half; x++) padd(x, y, k, k * 4 / 5, k / 2);
            }
        }
    }
}

static void draw_bone(int x, int y, int bob) {
    /* white bone with soft glow */
    glow_circle(x, y + bob, 12, 40, 36, 20);
    u32 c = RGB(250, 244, 226), o = RGB(60, 44, 40);
    for (int pass = 0; pass < 2; pass++) {
        u32 cc = pass ? c : o; int g = pass ? 0 : 1;
        fill_rect(x - 5 - g, y - 1 + bob - g, 10 + 2 * g, 3 + 2 * g, cc);
        fill_circle(x - 6, y - 2 + bob, 2 + g, cc); fill_circle(x - 6, y + 2 + bob, 2 + g, cc);
        fill_circle(x + 6, y - 2 + bob, 2 + g, cc); fill_circle(x + 6, y + 2 + bob, 2 + g, cc);
    }
    pset(x - 3, y - 1 + bob, RGB(255, 255, 255));
}

static void draw_knock(const Knock *k) {
    int x = (int)k->x - icx, y = (int)k->y - icy;
    if (x < -20 || x > SCREEN_W + 20 || y < -20 || y > SCREEN_H + 20) return;
    int lying = k->state == 2 || (k->state == 1 && ((k->rot / 4) & 1));
    if (k->kind == 0) { /* soda can */
        if (!lying) { fill_rect(x - 3, y - 9, 6, 9, RGB(220, 40, 60)); fill_rect(x - 3, y - 9, 6, 1, RGB(200, 200, 210)); fill_rect(x - 2, y - 6, 2, 3, RGB(250, 240, 240)); }
        else { fill_rect(x - 5, y - 6, 9, 6, RGB(220, 40, 60)); fill_rect(x + 4, y - 6, 1, 6, RGB(200, 200, 210)); }
    } else if (k->kind == 1) { /* flower pot */
        if (!lying) {
            fill_rect(x - 4, y - 7, 8, 7, RGB(190, 96, 60)); fill_rect(x - 5, y - 8, 10, 2, RGB(210, 116, 76));
            fill_circle(x - 2, y - 11, 2, RGB(70, 170, 80)); fill_circle(x + 2, y - 12, 2, RGB(60, 150, 70)); pset(x, y - 14, RGB(250, 120, 170));
        } else { fill_rect(x - 6, y - 5, 9, 5, RGB(190, 96, 60)); fill_circle(x + 5, y - 3, 2, RGB(70, 170, 80)); }
    } else { /* bottle */
        if (!lying) { fill_rect(x - 2, y - 10, 5, 10, RGB(60, 160, 90)); fill_rect(x - 1, y - 14, 3, 4, RGB(60, 160, 90)); pset(x - 1, y - 8, RGB(180, 250, 200)); }
        else { fill_rect(x - 7, y - 4, 10, 4, RGB(60, 160, 90)); fill_rect(x + 3, y - 3, 4, 2, RGB(60, 160, 90)); }
    }
}

static void draw_nap(const Nap *n, int idx) {
    int x = (int)n->x - icx, y = (int)n->y - icy;
    if (x < -40 || x > SCREEN_W + 40 || y < -40 || y > SCREEN_H + 40) return;
    /* cardboard box with a cushion */
    fill_rect(x - 15, y - 12, 30, 12, RGB(170, 124, 76));
    fill_rect(x - 15, y - 12, 30, 2, RGB(196, 150, 96));
    fill_rect(x - 17, y - 15, 6, 4, RGB(150, 108, 64));
    fill_rect(x + 11, y - 15, 6, 4, RGB(150, 108, 64));
    fill_rect(x - 12, y - 14, 24, 4, n->done ? RGB(130, 170, 220) : RGB(220, 120, 150));
    fill_rect(x - 4, y - 8, 8, 1, RGB(120, 84, 50));
    (void)idx;
}

static void draw_robot(const Robot *r, int idx) {
    int x = (int)r->x - icx, y = (int)r->y - icy;
    if (x < -40 || x > SCREEN_W + 40 || y < -60 || y > SCREEN_H + 20) return;
    static const u32 TINT[3] = { RGB(150, 156, 172), RGB(176, 150, 120), RGB(120, 160, 170) };
    u32 body = TINT[r->tint];
    int walking = r->emote == 0 && r->timer > 50;
    int bob = walking ? ((frame / 8) & 1) : 0;
    /* shadow */
    for (int i = -10; i <= 10; i++) pblend(x + i, y, RGB(0, 0, 0), 90);
    /* legs */
    fill_rect(x - 6, y - 7 + (walking && (frame / 8) & 1 ? -1 : 0), 4, 7, RGB(60, 62, 76));
    fill_rect(x + 2, y - 7 + (walking && !((frame / 8) & 1) ? -1 : 0), 4, 7, RGB(60, 62, 76));
    /* body */
    int by = y - 22 - bob;
    fill_rect(x - 10, by, 20, 16, body);
    fill_rect(x - 10, by, 20, 2, shade(body, 1.2f));
    fill_rect(x - 10, by + 13, 20, 3, shade(body, 0.7f));
    fill_rect(x + 6 * r->dir - 2, by + 5, 3, 3, ((frame / 20 + idx) & 1) ? RGB(255, 200, 60) : RGB(90, 70, 40));
    fill_rect(x - 7 * r->dir - 1, by + 4, 2, 7, shade(body, 0.8f));
    /* head monitor */
    int hy = by - 14;
    fill_rect(x - 10, hy, 20, 14, RGB(56, 60, 74));
    fill_rect(x - 8, hy + 2, 16, 10, RGB(14, 28, 32));
    u32 face = RGB(90, 240, 220);
    int fx = x + r->dir;
    if (r->emote > 0 && r->emote_kind == 2) {
        u32 pink = RGB(255, 110, 170);
        draw_char('@', fx - 7, hy + 3, 1, pink); draw_char('@', fx + 2, hy + 3, 1, pink);
    } else if (r->emote > 0) {
        pset(fx - 5, hy + 6, face); pset(fx - 4, hy + 5, face); pset(fx - 3, hy + 6, face);
        pset(fx + 2, hy + 6, face); pset(fx + 3, hy + 5, face); pset(fx + 4, hy + 6, face);
        fill_rect(fx - 2, hy + 8, 4, 1, face);
    } else {
        int blink = ((frame + idx * 50) % 200) < 6;
        fill_rect(fx - 5, hy + 4 + (blink ? 2 : 0), 2, blink ? 1 : 3, face);
        fill_rect(fx + 3, hy + 4 + (blink ? 2 : 0), 2, blink ? 1 : 3, face);
    }
    glow_circle(x, hy + 7, 14, 6, 22, 20);
    /* antenna */
    fill_rect(x - 1, hy - 5, 1, 5, RGB(90, 90, 104));
    if ((frame / 30 + idx) & 1) glow_circle(x - 1, hy - 6, 4, 120, 30, 30);
    pset(x - 1, hy - 6, RGB(255, 80, 80));
}

static void bubble(int x, int y, const char *txt) {
    int w = text_w(txt, 1) + 10, h = 15;
    int bx = clampi(x - w / 2, 2, SCREEN_W - w - 2), by = y - h;
    fill_rect(bx, by, w, h, RGB(250, 250, 255));
    frame_rect(bx, by, w, h, RGB(30, 26, 40));
    fill_rect(x - 2, by + h, 5, 2, RGB(250, 250, 255));
    pset(x - 3, by + h, RGB(30, 26, 40)); pset(x + 3, by + h, RGB(30, 26, 40));
    draw_text(txt, bx + 5, by + 4, 1, RGB(30, 26, 40));
}

static void prompt(int x, int y, const char *label) {
    int bob = (frame / 10) & 1;
    y -= bob;
    int w = text_w(label, 1) + 18;
    panel(x - w / 2, y - 12, w, 13, RGB(120, 250, 170));
    /* triangle button icon */
    for (int j = 0; j < 6; j++) for (int i = -j / 2 - 1; i <= j / 2; i++) pset(x - w / 2 + 7 + i, y - 9 + j, RGB(120, 250, 170));
    draw_text(label, x - w / 2 + 13, y - 9, 1, RGB(255, 255, 255));
}

static int teddy_frame(void) {
    if (T.nap > 0) return DF_LIE + ((frame / 45) & 1);
    if (T.bark > 0) return DF_BARK + ((T.bark / 6) & 1);
    if (!T.ground) return T.vy < 0 ? DF_JUMP : DF_FALL;
    float s = fabsf(T.vx);
    if (s > 2.3f) return DF_RUN + ((int)(T.animf * 1.3f) & 7);
    if (s > 0.15f) return DF_WALK + ((int)(T.animf * 1.5f) & 7);
    if (T.idle > 1200) return DF_LIE + ((frame / 45) & 1);
    if (T.idle > 300) return DF_SIT + ((frame / 25) & 1);
    return DF_IDLE + ((frame / 14) & 3);
}

static void render_world(int show_teddy) {
    render_background();
    render_tiles(0);
    render_signs();
    render_lamps(0);
    render_tiles(1);
    for (int i = 0; i < NUM_NAPS; i++) draw_nap(&naps[i], i);
    for (int i = 0; i < NUM_KNOCK; i++) draw_knock(&knocks[i]);
    for (int i = 0; i < NUM_BONES; i++) {
        if (!bones[i].alive) continue;
        int x = (int)bones[i].x - icx, y = (int)bones[i].y - icy;
        if (x < -20 || x > SCREEN_W + 20 || y < -20 || y > SCREEN_H + 20) continue;
        draw_bone(x, y, (int)(sinf((frame + i * 23) * 0.07f) * 2));
    }
    for (int i = 0; i < NUM_ROBOTS; i++) draw_robot(&robots[i], i);
    if (show_teddy) {
        int x = (int)T.x - icx, y = (int)T.y - icy;
        if (T.ground) for (int i = -14; i <= 14; i++) pblend(x + i, y, RGB(0, 0, 0), 110 - abs(i) * 5);
        blit_rgba(dog_frames[teddy_frame()], DOG_W, DOG_H, x - DOG_ANCHOR_X + (T.face < 0 ? 0 : 0), y - DOG_ANCHOR_Y, T.face < 0);
    }
    render_lamps(1);
    /* rain */
    for (int i = 0; i < 160; i++) {
        int x = (int)rain[i].x, y = (int)rain[i].y;
        for (int k = 0; k < rain[i].len; k++) padd(x + k / 4, y - k, 28, 34, 48);
    }
}

static void render_hud(void) {
    char b[48];
    panel(6, 6, 74, 18, RGB(250, 220, 140));
    draw_bone(18, 15, 0);
    snprintf(b, sizeof(b), "%d/%d", got_bones, NUM_BONES);
    text_sh(b, 30, 11, 1, RGB(255, 255, 255));

    int tx = (int)T.x - icx, ty = (int)T.y - icy;
    if (T.bark > 0) bubble(tx + T.face * 18, ty - 46, "WOOF!");
    if (T.nap > 0) {
        for (int k = 0; k < 3; k++) {
            int ph = (int)((frame + k * 40) % 120);
            draw_text("Z", tx + 14 + ph / 8, ty - 30 - ph / 4, 1 + (ph > 60), RGB(200, 220, 255));
        }
    }
    for (int i = 0; i < NUM_ROBOTS; i++) {
        Robot *r = &robots[i];
        int x = (int)r->x - icx, y = (int)r->y - icy;
        if (r->emote > 0) bubble(x, y - 48, robot_say[i]);
        else if (T.nap == 0 && fabsf(r->x - T.x) < 30 && fabsf(r->y - T.y) < 12) prompt(x, y - 46, "PET");
    }
    if (T.nap == 0)
        for (int i = 0; i < NUM_NAPS; i++)
            if (fabsf(naps[i].x - T.x) < 22 && fabsf(naps[i].y - T.y) < 6 && T.ground)
                prompt((int)naps[i].x - icx, (int)naps[i].y - icy - 34, "NAP");

    if (hint_t > 0) {
        const char *h = "X JUMP  O RUN  SQUARE BARK  START HELP";
        panel(SCREEN_W - text_w(h, 1) - 16, 6, text_w(h, 1) + 10, 15, RGB(120, 200, 255));
        text_sh(h, SCREEN_W - text_w(h, 1) - 11, 10, 1, RGB(255, 255, 255));
    }
    if (toast_t > 0) {
        int w = text_w(toast, 1) + 20;
        int y = SCREEN_H - 28 + (toast_t < 12 ? (12 - toast_t) * 3 : 0);
        panel((SCREEN_W - w) / 2, y, w, 18, RGB(255, 120, 200));
        text_c(toast, y + 6, 1, RGB(255, 236, 170));
    }
    if (win_t > 0) {
        panel(80, 76, 320, 84, RGB(255, 220, 90));
        neon_text("ALL BONES FOUND!", (SCREEN_W - text_w("ALL BONES FOUND!", 3)) / 2, 90, 3, RGB(255, 200, 60));
        text_c("GOOD BOY, TEDDY!", 124, 2, RGB(255, 255, 255));
        snprintf(b, sizeof(b), "TIME %u:%02u", (unsigned)(play_frames / 3600), (unsigned)((play_frames / 60) % 60));
        text_c(b, 146, 1, RGB(220, 220, 220));
    }
}

static void stat_row(int y, const char *label, int have, int total, u32 col) {
    char b[32];
    text_sh(label, 110, y, 1, RGB(230, 230, 240));
    snprintf(b, sizeof(b), "%d/%d", have, total);
    text_sh(b, 330, y, 1, have == total ? RGB(255, 220, 90) : RGB(255, 255, 255));
    fill_rect(110, y + 10, 260, 3, RGB(40, 34, 60));
    fill_rect(110, y + 10, 260 * have / (total ? total : 1), 3, col);
}

static void render_stats(void) {
    darken(0, 0, SCREEN_W, SCREEN_H);
    panel(60, 16, 360, 240, RGB(255, 90, 180));
    neon_text("TEDDY'S NIGHT OUT", (SCREEN_W - text_w("TEDDY'S NIGHT OUT", 2)) / 2, 28, 2, RGB(255, 80, 170));
    stat_row(64, "BONES FOUND", got_bones, NUM_BONES, RGB(250, 230, 160));
    stat_row(90, "THINGS KNOCKED OVER", got_knock, NUM_KNOCK, RGB(255, 120, 80));
    stat_row(116, "ROBOT FRIENDS", got_robots, NUM_ROBOTS, RGB(90, 240, 220));
    stat_row(142, "COZY NAPS", got_naps, NUM_NAPS, RGB(160, 140, 255));
    int tot = got_bones + got_knock + got_robots + got_naps, all = NUM_BONES + NUM_KNOCK + NUM_ROBOTS + NUM_NAPS;
    char b[48];
    snprintf(b, sizeof(b), "COMPLETE %d%%   TIME %u:%02u", tot * 100 / all, (unsigned)(play_frames / 3600), (unsigned)((play_frames / 60) % 60));
    text_c(b, 170, 1, RGB(255, 236, 170));
    /* city strip map */
    int mx0 = 80, my0 = 236, mw = 320;
    for (int x = 0; x < LW; x++) {
        int top = GROUND;
        for (int y = 0; y < GROUND; y++) if (bgt[y][x] != BG_AIR && bgt[y][x] != BG_PIPE) { top = y; break; }
        int h = (GROUND - top) * 2;
        fill_rect(mx0 + x * mw / LW, my0 - h, 1, h + 1, RGB(70, 60, 110));
    }
    fill_rect(mx0, my0 + 1, mw, 1, RGB(140, 130, 170));
    for (int i = 0; i < NUM_NAPS; i++) fill_rect(mx0 + (int)(naps[i].x / TS) * mw / LW - 1, my0 - (GROUND - (int)(naps[i].y / TS)) * 2 - 3, 3, 3, naps[i].done ? RGB(130, 170, 220) : RGB(220, 120, 150));
    if ((frame / 10) & 1) fill_rect(mx0 + (int)(T.x / TS) * mw / LW - 2, my0 - (GROUND - (int)(T.y / TS)) * 2 - 4, 5, 5, RGB(255, 255, 255));
    text_sh("CITY MAP", mx0, my0 - 52, 1, RGB(200, 190, 230));
}

static void render_pause(void) {
    darken(0, 0, SCREEN_W, SCREEN_H);
    panel(60, 18, 360, 236, RGB(90, 230, 240));
    neon_text("PAUSED", (SCREEN_W - text_w("PAUSED", 3)) / 2, 30, 3, RGB(60, 220, 240));
    static const char *L[] = {
        "D-PAD / STICK    WALK",
        "HOLD CIRCLE      RUN",
        "CROSS            JUMP  (HOLD = HIGHER)",
        "DOWN + CROSS     DROP THROUGH LEDGE",
        "SQUARE           BARK",
        "TRIANGLE         PET ROBOT / NAP IN BOX",
        "SELECT           STATS + CITY MAP",
        "START            RESUME",
    };
    for (int i = 0; i < 8; i++) text_sh(L[i], 84, 70 + i * 15, 1, RGB(255, 255, 255));
    text_c("CLIMB THE NEON CITY, MAKE ROBOT FRIENDS,", 200, 1, RGB(255, 236, 170));
    text_c("KNOCK THINGS OVER AND FIND ALL THE BONES!", 214, 1, RGB(255, 236, 170));
    blit_rgba(dog_frames[DF_IDLE + ((frame / 14) & 3)], DOG_W, DOG_H, 340, 16, 0);
}

static void render_title(void) {
    float t = frame * 0.6f;
    float span = WORLD_W - SCREEN_W;
    float px = fmodf(t, span * 2);
    if (px > span) px = span * 2 - px;
    camx = px; camy = WORLD_H - SCREEN_H - 30;
    icx = (int)camx; icy = (int)camy;
    render_world(0);
    blend_rect(0, 0, SCREEN_W, SCREEN_H, RGB(10, 6, 24), 120);
    blit_rgba(dog_big, BIG_W, BIG_H, 18, SCREEN_H - BIG_H - 8, 0);
    neon_text("TEDDY", 196, 46, 7, RGB(255, 60, 160));
    neon_text("NEON CITY STROLL", 200, 108, 2, RGB(60, 220, 240));
    if ((frame / 30) & 1) text_sh("PRESS START", 260, 170, 2, RGB(255, 255, 255));
    text_sh("A COZY LITTLE DOG ADVENTURE", 222, 214, 1, RGB(210, 200, 230));
    text_sh("HOMEBREW FOR PSP", 268, 228, 1, RGB(160, 150, 190));
}

void game_render(u32 *out, int stride) {
    fb = out; fbs = stride;
    if (state == ST_TITLE) { render_title(); return; }
    update_camera(T.x, T.y, 0);
    render_world(1);
    if (state == ST_PLAY) render_hud();
    else if (state == ST_STATS) render_stats();
    else render_pause();
}

#ifdef HOST_DEBUG
void game_debug_teleport(float x, float y) { T.x = x; T.y = y; T.vy = 0; update_camera(T.x, T.y, 1); }
float game_debug_tx(void) { return T.x; }
float game_debug_ty(void) { return T.y; }
int game_debug_bone(int i, float *x, float *y) { *x = bones[i].x; *y = bones[i].y; return bones[i].alive; }
int game_debug_counts(int *k, int *r, int *n) { *k = got_knock; *r = got_robots; *n = got_naps; return got_bones; }
#endif
#ifdef HOST_DEBUG
void game_debug_robot(int i, float *x, float *y) { *x = robots[i].x; *y = robots[i].y; }
#endif
