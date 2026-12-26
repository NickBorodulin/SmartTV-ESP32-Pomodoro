#include "flip_face.h"
#include "theme.h"
#include "flip_wx_icons.h"
#include "display.h"
#include "i18n.h"
#include "pomodoro.h"
#include "settings.h"
#include "weather.h"
#include "wifi.h"

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include "esp_timer.h"

/* Port of face_flip.cpp from smalltv-pomodoro (GPL-3.0, davicorrea0).
 * Bebas Neue vector outlines + original 3D flap geometry; the blocking
 * uiMillis loop is replaced by a non-blocking state machine driven by the
 * main loop. Text/pills use our 6x8 facepack glyphs. */

#define FL_RGB(r,g,b) ((uint16_t)((((r) & 0xF8) << 8) | (((g) & 0xFC) << 3) | ((b) >> 3)))
#define FL_PI 3.14159265358979f
#define FLIP_CH 720

#define FL_BG    theme_color(THEME_COLOR_FLIP_BG)
#define FL_CARD  theme_color(THEME_COLOR_FLIP_CARD)
#define FL_TEXT  theme_color(THEME_COLOR_FLIP_TEXT)
#define FL_MUTED theme_color(THEME_COLOR_FLIP_MUTED)
#define FL_SHORT theme_color(THEME_COLOR_FLIP_SHORT)

static const int16_t FLIP_PT[588][2] = {
  {200, 720}, {162, 717}, {129, 709}, {100, 694}, {76, 674}, {57, 649}, {44, 619}, {36, 584},
  {33, 544}, {33, 544}, {33, 176}, {36, 136}, {44, 102}, {57, 71}, {76, 46}, {100, 26},
  {129, 12}, {162, 3}, {200, 0}, {200, 0}, {238, 3}, {272, 12}, {300, 26}, {324, 46},
  {343, 71}, {356, 102}, {364, 136}, {367, 176}, {367, 176}, {367, 544}, {364, 584}, {356, 619},
  {343, 649}, {324, 674}, {300, 694}, {272, 709}, {238, 717}, {200, 720}, {200, 720}, {200, 620},
  {232, 612}, {251, 589}, {257, 551}, {257, 551}, {257, 169}, {251, 131}, {232, 108}, {200, 100},
  {200, 100}, {168, 108}, {149, 131}, {143, 169}, {143, 169}, {143, 551}, {149, 589}, {168, 612},
  {200, 620}, {200, 620}, {195, 710}, {195, 176}, {80, 176}, {80, 98}, {122, 96}, {156, 90},
  {181, 79}, {201, 64}, {217, 41}, {231, 10}, {231, 10}, {305, 10}, {305, 710}, {195, 710},
  {39, 710}, {39, 634}, {42, 586}, {50, 544}, {63, 506}, {77, 478}, {97, 449}, {120, 419},
  {149, 387}, {149, 387}, {177, 356}, {201, 327}, {219, 300}, {234, 276}, {247, 245}, {254, 213},
  {257, 180}, {257, 180}, {253, 142}, {243, 118}, {225, 104}, {200, 100}, {200, 100}, {168, 108},
  {149, 131}, {143, 169}, {143, 169}, {143, 244}, {39, 244}, {39, 176}, {42, 136}, {50, 101},
  {63, 71}, {81, 46}, {104, 26}, {133, 11}, {165, 3}, {203, 0}, {203, 0}, {241, 3},
  {274, 11}, {302, 26}, {325, 46}, {343, 71}, {357, 101}, {364, 136}, {367, 176}, {367, 176},
  {364, 218}, {353, 260}, {337, 301}, {318, 333}, {295, 367}, {266, 403}, {231, 441}, {231, 441},
  {202, 473}, {180, 502}, {165, 526}, {152, 559}, {148, 595}, {148, 595}, {148, 610}, {357, 610},
  {357, 710}, {39, 710}, {197, 720}, {159, 717}, {126, 709}, {98, 695}, {75, 675}, {56, 650},
  {43, 620}, {36, 586}, {33, 546}, {33, 546}, {33, 489}, {137, 489}, {137, 551}, {143, 589},
  {162, 612}, {194, 620}, {194, 620}, {219, 616}, {237, 603}, {247, 578}, {251, 541}, {251, 541},
  {251, 484}, {247, 443}, {234, 416}, {212, 400}, {179, 395}, {179, 395}, {142, 395}, {142, 295},
  {182, 295}, {211, 291}, {232, 278}, {244, 255}, {248, 221}, {248, 221}, {248, 170}, {244, 139},
  {233, 117}, {216, 104}, {193, 100}, {193, 100}, {164, 107}, {146, 129}, {140, 165}, {140, 165},
  {140, 211}, {36, 211}, {36, 174}, {39, 134}, {46, 100}, {59, 70}, {78, 45}, {109, 20},
  {149, 5}, {197, 0}, {197, 0}, {245, 5}, {285, 20}, {317, 45}, {335, 69}, {348, 99},
  {355, 133}, {358, 173}, {358, 173}, {358, 198}, {353, 249}, {339, 290}, {315, 319}, {280, 339},
  {280, 339}, {280, 341}, {317, 362}, {342, 393}, {356, 434}, {361, 485}, {361, 485}, {361, 547},
  {358, 587}, {351, 621}, {338, 651}, {320, 676}, {296, 695}, {268, 709}, {235, 717}, {197, 720},
  {197, 720}, {225, 710}, {225, 583}, {15, 583}, {15, 483}, {215, 10}, {335, 10}, {335, 483},
  {387, 483}, {387, 583}, {335, 583}, {335, 710}, {225, 710}, {115, 483}, {225, 483}, {225, 210},
  {223, 210}, {115, 483}, {202, 720}, {164, 717}, {132, 709}, {103, 694}, {80, 675}, {62, 649},
  {49, 619}, {41, 584}, {38, 544}, {38, 544}, {38, 489}, {142, 489}, {142, 552}, {148, 590},
  {167, 612}, {199, 620}, {199, 620}, {231, 612}, {250, 590}, {256, 552}, {256, 552}, {256, 395},
  {250, 357}, {231, 334}, {199, 326}, {199, 326}, {167, 334}, {148, 357}, {142, 395}, {142, 395},
  {142, 401}, {38, 401}, {58, 10}, {348, 10}, {348, 110}, {156, 110}, {147, 277}, {149, 277},
  {173, 249}, {205, 232}, {244, 226}, {244, 226}, {281, 231}, {311, 244}, {335, 267}, {352, 298},
  {363, 338}, {366, 386}, {366, 386}, {366, 544}, {363, 584}, {356, 619}, {342, 649}, {324, 675},
  {301, 694}, {273, 709}, {240, 717}, {202, 720}, {202, 720}, {203, 720}, {165, 717}, {132, 709},
  {103, 694}, {79, 674}, {60, 649}, {47, 619}, {39, 584}, {36, 544}, {36, 544}, {36, 182},
  {39, 139}, {47, 102}, {60, 71}, {78, 46}, {102, 26}, {131, 11}, {165, 3}, {204, 0},
  {204, 0}, {242, 3}, {275, 11}, {303, 26}, {326, 46}, {344, 71}, {358, 101}, {365, 136},
  {368, 176}, {368, 176}, {368, 189}, {264, 189}, {264, 169}, {258, 131}, {239, 108}, {207, 100},
  {207, 100}, {180, 105}, {161, 119}, {150, 145}, {146, 186}, {146, 186}, {146, 320}, {148, 320},
  {172, 286}, {205, 266}, {248, 259}, {248, 259}, {285, 264}, {315, 277}, {339, 300}, {356, 331},
  {367, 371}, {370, 419}, {370, 419}, {370, 544}, {367, 584}, {359, 619}, {346, 649}, {327, 674},
  {303, 694}, {275, 709}, {241, 717}, {203, 720}, {203, 720}, {203, 620}, {235, 612}, {254, 590},
  {260, 552}, {260, 552}, {260, 428}, {254, 390}, {235, 367}, {203, 359}, {203, 359}, {171, 367},
  {152, 390}, {146, 428}, {146, 428}, {146, 552}, {152, 590}, {171, 612}, {203, 620}, {203, 620},
  {80, 710}, {256, 110}, {34, 110}, {34, 10}, {364, 10}, {364, 106}, {192, 710}, {80, 710},
  {200, 720}, {161, 717}, {127, 709}, {97, 695}, {73, 676}, {53, 651}, {39, 621}, {31, 587},
  {28, 547}, {28, 547}, {28, 485}, {32, 437}, {45, 398}, {67, 366}, {100, 342}, {100, 342},
  {100, 340}, {70, 317}, {49, 288}, {36, 249}, {32, 202}, {32, 202}, {32, 173}, {35, 133},
  {43, 99}, {56, 69}, {76, 45}, {100, 25}, {128, 11}, {162, 3}, {200, 0}, {200, 0},
  {238, 3}, {272, 11}, {300, 25}, {325, 45}, {344, 69}, {357, 99}, {365, 133}, {368, 173},
  {368, 173}, {368, 202}, {364, 248}, {351, 287}, {330, 317}, {300, 340}, {300, 340}, {300, 342},
  {333, 366}, {355, 398}, {368, 437}, {372, 485}, {372, 485}, {372, 547}, {369, 587}, {361, 621},
  {347, 651}, {328, 676}, {303, 695}, {273, 709}, {239, 717}, {200, 720}, {200, 720}, {200, 295},
  {232, 287}, {252, 264}, {258, 225}, {258, 225}, {258, 170}, {252, 131}, {232, 108}, {200, 100},
  {200, 100}, {168, 108}, {148, 131}, {142, 170}, {142, 170}, {142, 225}, {148, 264}, {168, 287},
  {200, 295}, {200, 295}, {200, 620}, {227, 615}, {247, 600}, {258, 576}, {262, 541}, {262, 541},
  {262, 474}, {258, 439}, {247, 415}, {227, 400}, {200, 395}, {200, 395}, {173, 400}, {154, 415},
  {142, 439}, {138, 474}, {138, 474}, {138, 541}, {142, 576}, {154, 600}, {173, 615}, {200, 620},
  {200, 620}, {196, 720}, {158, 717}, {126, 709}, {97, 694}, {74, 675}, {56, 649}, {43, 619},
  {35, 584}, {32, 544}, {32, 544}, {32, 531}, {136, 531}, {136, 551}, {142, 589}, {161, 612},
  {193, 620}, {193, 620}, {220, 615}, {239, 601}, {250, 575}, {254, 534}, {254, 534}, {254, 400},
  {252, 400}, {228, 434}, {195, 454}, {152, 461}, {152, 461}, {115, 456}, {85, 443}, {61, 420},
  {44, 389}, {33, 349}, {30, 301}, {30, 301}, {30, 176}, {33, 136}, {41, 102}, {54, 71},
  {73, 46}, {97, 26}, {126, 12}, {159, 3}, {197, 0}, {197, 0}, {235, 3}, {269, 12},
  {297, 26}, {321, 46}, {340, 71}, {353, 102}, {361, 136}, {364, 176}, {364, 176}, {364, 538},
  {361, 581}, {354, 618}, {340, 649}, {322, 675}, {298, 694}, {270, 709}, {235, 717}, {196, 720},
  {196, 720}, {197, 361}, {229, 353}, {248, 330}, {254, 292}, {254, 292}, {254, 168}, {248, 130},
  {229, 108}, {197, 100}, {197, 100}, {165, 108}, {146, 130}, {140, 168}, {140, 168}, {140, 292},
  {146, 330}, {165, 353}, {197, 361}, {197, 361},
  {50, 216}, {130, 216}, {130, 296}, {50, 296}, {50, 424}, {130, 424}, {130, 504}, {50, 504},  // ':' (dois quadrados)
};
static const uint16_t FLIP_CEND[18] = {39, 58, 72, 138, 225, 237, 242, 301, 365, 384, 392, 455, 474, 497, 561, 580, 584, 588};  // fim (exclusivo) de cada contorno
static const uint8_t FLIP_DIG[11] = {0, 2, 3, 4, 5, 7, 8, 10, 11, 14, 16};  // primeiro contorno de cada dígito



static const int FL_W = 108, FL_H = 124, FL_HALF = 62, FL_Y = 40;
static const int FL_EXT = 4;             // folga lateral: a borda da aba "cresce" em perspectiva
static const int FL_BW = FL_W + 2 * FL_EXT;
static const int FL_DTOP = 17;           // topo do dígito dentro do cartão (dígito = 720/8 = 90 px)
static const int FL_X0 = 8, FL_X1 = 124;     // cartão das horas e dos minutos
static const int16_t FL_X[2] = {FL_X0, FL_X1};
static const float FL_D = 14.0f * FL_HALF;  // distância do observador (perspectiva sutil)
#define FL_TOP theme_color(THEME_COLOR_FLIP_TOP)
#define FL_BOT theme_color(THEME_COLOR_FLIP_BOTTOM)
#define FL_FG  theme_color(THEME_COLOR_FLIP_FG)
static const uint8_t FL_CORNER[10] = {7, 5, 3, 2, 2, 1, 1, 0, 0, 0};  // recuo dos cantos arredondados (raio 10)

static int s_band_y;

static uint32_t fl_now_ms(void)
{
    return (uint32_t)(esp_timer_get_time() / 1000);
}

static uint16_t fl_mix16(uint16_t a, uint16_t b, int n)
{
    if (n <= 0) return a;
    if (n >= 16) return b;
    int ar = (a >> 11) & 31, ag = (a >> 5) & 63, ab = a & 31;
    int br = (b >> 11) & 31, bg = (b >> 5) & 63, bb = b & 31;
    return (uint16_t)(((ar + (br - ar) * n / 16) << 11) |
                      ((ag + (bg - ag) * n / 16) << 5) |
                      (ab + (bb - ab) * n / 16));
}

static void fl_span(uint8_t *cov, int a, int b)
{
    if (a < 0) a = 0;
    if (b > FL_BW * 16) b = FL_BW * 16;
    if (b <= a) return;
    int ia = a >> 4, ib = b >> 4;
    if (ia == ib) { cov[ia] += (uint8_t)(b - a); return; }
    cov[ia] += (uint8_t)(16 - (a & 15));
    for (int i = ia + 1; i < ib; ++i) cov[i] += 16;
    if (ib < FL_BW) cov[ib] += (uint8_t)(b & 15);
}

static void fl_subline(uint8_t *cov, int d, int ox16, int sy, int sx16)
{
    if (sy < 0 || sy >= FLIP_CH) return;
    int xs[24], n = 0;
    for (int c = FLIP_DIG[d]; c < FLIP_DIG[d + 1]; ++c) {
        int s = c ? FLIP_CEND[c - 1] : 0, e = FLIP_CEND[c];
        if (e <= s) continue;
        int prevI = e - 1;
        int prevY = FLIP_PT[prevI][1];
        for (int i = s; i < e; ++i) {
            int curY = FLIP_PT[i][1];
            if ((prevY <= sy && sy < curY) || (curY <= sy && sy < prevY)) {
                int ax = FLIP_PT[prevI][0], bx = FLIP_PT[i][0];
                if (n < 24) xs[n++] = ax * 16 + (sy - prevY) * (bx - ax) * 16 / (curY - prevY);
            }
            prevI = i;
            prevY = curY;
        }
    }
    for (int i = 1; i < n; ++i)
        for (int k = i; k > 0 && xs[k] < xs[k - 1]; --k) {
            int t = xs[k]; xs[k] = xs[k - 1]; xs[k - 1] = t;
        }
    const int c16 = FL_BW * 8;
    for (int k = 0; k + 1 < n; k += 2) {
        int a = ox16 + xs[k] / 8, b = ox16 + xs[k + 1] / 8;
        fl_span(cov, c16 + (a - c16) * sx16 / 16, c16 + (b - c16) * sx16 / 16);
    }
}

static void fl_row(int cx, int yr, int value, float srcTop, float dy, int shade, float sx)
{
    int screen_y = FL_Y + yr;
    if (screen_y < s_band_y || screen_y >= s_band_y + DISPLAY_BAND_HEIGHT) return;
    uint8_t cov[FL_BW];
    memset(cov, 0, sizeof(cov));
    int sx16 = (int)(sx * 16 + 0.5f);
    if (value >= 0) {
        for (int j = 0; j < 4; ++j) {
            int sy = (int)((srcTop + (j + 0.5f) * dy / 4 - FL_DTOP) * 8);
            fl_subline(cov, value / 10, (FL_EXT + 4) * 16, sy, sx16);
            fl_subline(cov, value % 10, (FL_EXT + 54) * 16, sy, sx16);
        }
    }
    uint16_t bg = srcTop < FL_HALF ? FL_TOP : FL_BOT;
    uint16_t pal[17], b = fl_mix16(bg, FL_BG, shade), f = fl_mix16(FL_FG, FL_BG, shade);
    for (int i = 0; i <= 16; ++i) pal[i] = fl_mix16(b, f, i);
    int sr = (int)srcTop;
    int inset = sr < 10 ? FL_CORNER[sr < 0 ? 0 : sr]
                        : sr >= FL_H - 10 ? FL_CORNER[FL_H - 1 - sr] : 0;
    float half = (FL_W / 2.0f - inset) * sx;
    int l = (int)(FL_BW / 2.0f - half + 0.5f);
    int r = (int)(FL_BW / 2.0f + half + 0.5f);
    uint16_t row[FL_BW];
    for (int x = 0; x < FL_BW; ++x) {
        int c = cov[x] > 64 ? 64 : cov[x];
        row[x] = (x < l || x >= r) ? FL_BG : pal[(c + 2) / 4];
    }
    for (int x = 0; x < FL_BW; ) {
        int y = x + 1;
        while (y < FL_BW && row[y] == row[x]) ++y;
        if (row[x] != FL_BG) display_fill_rect(cx - FL_EXT + x, screen_y, y - x, 1, row[x]);
        x = y;
    }
}

static void flip_top_half(int cx, int oldV, int newV, float th)
{
    float a = th * FL_PI / 180.0f, ca = cosf(a), sa = sinf(a);
    float dyMax = th < 90 ? FL_HALF * ca * FL_D / (FL_D - FL_HALF * sa) : 0;
    int shadow = (int)((90 - th) / 90 * 5);
    for (int yr = 0; yr < FL_HALF - 1; ++yr) {
        float dy = FL_HALF - yr - 0.5f;
        if (th < 90 && dy <= dyMax) {
            float r = dy * FL_D / (FL_D * ca + dy * sa);
            float sx = FL_D / (FL_D - r * sa);
            float q = FL_D * ca + dy * sa, step = FL_D * FL_D * ca / (q * q);
            fl_row(cx, yr, oldV, FL_HALF - r - step / 2, step, (int)(th / 90 * 9), sx);
        } else {
            fl_row(cx, yr, newV, yr, 1, th < 90 ? shadow : 0, 1.0f);
        }
    }
}

static void flip_bottom_half(int cx, int oldV, int newV, float th)
{
    float phi = 180 - th;
    float a = phi * FL_PI / 180.0f, ca = cosf(a), sa = sinf(a);
    float dyMax = FL_HALF * ca * FL_D / (FL_D - FL_HALF * sa);
    int shadow = (int)((90 - phi) / 90 * 4);
    for (int yr = FL_HALF + 1; yr < FL_H; ++yr) {
        float dy = yr - FL_HALF + 0.5f;
        if (dy <= dyMax) {
            float r = dy * FL_D / (FL_D * ca + dy * sa);
            float sx = FL_D / (FL_D - r * sa);
            float q = FL_D * ca + dy * sa, step = FL_D * FL_D * ca / (q * q);
            fl_row(cx, yr, newV, FL_HALF + r - step / 2, step, (int)(phi / 90 * 7), sx);
        } else {
            fl_row(cx, yr, oldV, yr, 1, shadow, 1.0f);
        }
    }
}

static void fl_fill_circle(int cx, int cy, int r, uint16_t color)
{
    if (r <= 0) return;
    for (int dy = -r; dy <= r; ++dy) {
        int dx = (int)sqrtf((float)(r * r - dy * dy));
        display_fill_rect(cx - dx, cy + dy, 2 * dx + 1, 1, color);
    }
}

static void flip_hinge(int cx)
{
    display_fill_rect(cx - FL_EXT, FL_Y + FL_HALF - 1, FL_BW, 2, FL_BG);
    fl_fill_circle(cx, FL_Y + FL_HALF, 3, FL_BG);
    fl_fill_circle(cx + FL_W - 1, FL_Y + FL_HALF, 3, FL_BG);
}

static void flip_static(int cx, int v)
{
    for (int yr = 0; yr < FL_H; ++yr)
        if (yr != FL_HALF - 1 && yr != FL_HALF) fl_row(cx, yr, v, yr, 1, 0, 1.0f);
    flip_hinge(cx);
}


static void fl_text_center(int cx, int y, const char *s, int scale, uint16_t color)
{
    int w = display_text_width_6x8(s, scale);
    display_draw_text_6x8(cx - w / 2, y, s, scale, color);
}

static void fl_fill_round_rect(int x, int y, int w, int h, int r, uint16_t color)
{
    if (r > w / 2) r = w / 2;
    if (r > h / 2) r = h / 2;
    for (int dy = 0; dy < h; ++dy) {
        int inset = 0;
        if (r > 0 && (dy < r || dy >= h - r)) {
            int d = (dy < r) ? (r - dy - 1) : (dy - (h - r));
            int k = r * r - d * d;
            inset = r - (int)sqrtf((float)(k < 0 ? 0 : k));
        }
        display_fill_rect(x + inset, y + dy, w - inset * 2, 1, color);
    }
}


static const char *const TOMATE_FELIZ[16] = {
    "......gGGg......", "....gGGGGGGg....", "...rRRgGGgRRr...", "..rRRRRggRRRRr..",
    ".rRhhRRRRRRRRRr.", ".rRhRRRRRRRRRRr.", "rRRRRRRRRRRRRRRr", "rRRRRRRRRRRRRRRr",
    "rRRRRkRRRRkRRRRr", "rRRRRkRRRRkRRRRr", "rRRpRRRRRRRRpRRr", ".rRRRRkRRkRRRRr.",
    ".rRRRRRkkRRRRRr.", "..rrRRRRRRRRrr..", "....rrrrrrrr....", "................",
};
static const char *const TOMATE_COMEMORANDO[16] = {
    ".Y....gGGg....B.", "....gGGGGGGg....", "r..rRRgGGgRRr..r", ".rrRRRRggRRRRrr.",
    ".rRhhRRRRRRRRRr.", "BrRhRRRRRRRRRRrY", "rRRRRRRRRRRRRRRr", "rRRRRRRRRRRRRRRr",
    "rRRRRkRRRRkRRRRr", "rRRRkRkRRkRkRRRr", "rRRpRRRRRRRRpRRr", ".rRRRRkkkkRRRRr.",
    ".rRRRRkmmkRRRRr.", "..rrRRRkkRRRrr..", "....rrrrrrrr....", "................",
};
static uint16_t fl_tomato_color(char c)
{
    switch (c) {
    case 'R': return FL_RGB(232,64,47);
    case 'r': return FL_RGB(168,38,30);
    case 'h': return FL_RGB(255,145,120);
    case 'G': return FL_RGB(96,196,84);
    case 'g': return FL_RGB(46,128,52);
    case 'k': return FL_RGB(40,14,12);
    case 'p': return FL_RGB(255,160,160);
    case 'm': return FL_RGB(122,16,16);
    case 'Y': return FL_RGB(255,196,40);
    case 'B': return FL_RGB(79,141,255);
    default: return 0;
    }
}
static void draw_tomato_rows2(const char *const *rows, int x0, int y0, int scale)
{
    for (int y = 0; y < 16; ++y)
        for (int x = 0; x < 16; ++x) {
            char c = rows[y][x];
            if (c != '.') display_fill_rect(x0 + x*scale, y0 + y*scale, scale, scale, fl_tomato_color(c));
        }
}

static void flip_wx_sprite(const flip_wx_sprite_t *sp, int x, int y, int sc, uint8_t frame)
{
    const int frame_bytes = (sp->w * sp->h + 1) / 2;
    const uint8_t *px = sp->px + (frame % sp->frames) * frame_bytes;
    for (int i = 0; i < sp->w * sp->h; ++i) {
        uint8_t v = (i & 1) ? (px[i / 2] & 15) : (px[i / 2] >> 4);
        if (v == 0 || v > sp->pal_count) continue;
        display_fill_rect(x + (i % sp->w) * sc, y + (i / sp->w) * sc,
                          sc, sc, sp->pal[v - 1]);
    }
}

/* Animated port of the original wxPixIcon (ui.cpp): grid 24x24 at (x,y). */
static void flip_wx_icon(int x, int y, int sc, int c, bool day, uint16_t step)
{
    const bool rain = (c >= 51 && c <= 67) || (c >= 80 && c <= 82);
    const bool snow = (c >= 71 && c <= 77) || c == 85 || c == 86;
    const bool storm = c >= 95, fog = c == 45 || c == 48, drizzle = c >= 51 && c <= 57;
    static const int8_t DRIFT[8] = {0, 0, 1, 1, 0, 0, -1, -1};
    const int dx = DRIFT[(step / 4) % 8];
    const uint8_t sunF = (uint8_t)((step / 2) % 4);
    const uint16_t cloud = FL_RGB(214, 220, 230);
    const uint16_t dcloud = FL_RGB(120, 126, 138);
    #define WR(gx, gy, w, h, col) display_fill_rect(x + (gx) * sc, y + (gy) * sc, \
                                                    (w) * sc, (h) * sc, (col))
    if (c <= 2 && !day) {
        if (c == 0) {
            static const int8_t STAR[3][2] = {{19, 3}, {21, 13}, {14, 20}};
            for (int k = 0; k < 3; ++k) {
                int sx = STAR[k][0], sy = STAR[k][1];
                bool on = (step + k * 4) % 12 < 4;
                if (on) {
                    WR(sx - 1, sy, 3, 1, FL_RGB(150, 150, 120));
                    WR(sx, sy - 1, 1, 3, FL_RGB(150, 150, 120));
                }
                WR(sx, sy, 1, 1, on ? FL_RGB(255, 246, 200) : FL_RGB(120, 118, 96));
            }
            flip_wx_sprite(&WX_LUA, x + 3 * sc, y + 4 * sc, sc, 0);
            return;
        }
        flip_wx_sprite(&WX_LUA, x, y, sc, 0);
        flip_wx_sprite(&WX_NUVEM, x + (3 + dx) * sc, y + 12 * sc, sc, 0);
        return;
    }
    if (c == 0) { flip_wx_sprite(&WX_SOL, x, y, sc, sunF); return; }
    if (c <= 2) {
        flip_wx_sprite(&WX_SOL_P, x, y, sc, sunF);
        flip_wx_sprite(&WX_NUVEM, x + (3 + dx) * sc, y + 12 * sc, sc, 0);
        return;
    }
    if (fog) {
        flip_wx_sprite(&WX_NUVEM, x + 2 * sc, y + sc, sc, 0);
        for (int k = 0; k < 3; ++k) {
            int o = DRIFT[(step / 3 + k * 3) % 8] * (k == 1 ? -2 : 2);
            int bx = 1 + k * 2 + o, w = 20 - k * 3;
            WR(bx + 1, 14 + k * 4, w - 2, 1, cloud);
            WR(bx, 15 + k * 4, w, 1, dcloud);
        }
        return;
    }
    if (!rain && !snow && !storm) {
        flip_wx_sprite(&WX_NUVEM_ESCURA, x + (4 - dx) * sc, y + 3 * sc, sc, 0);
        flip_wx_sprite(&WX_NUVEM, x + dx * sc, y + 10 * sc, sc, 0);
        return;
    }
    const int top = 9;
    if (rain || storm) {
        int n = drizzle ? 3 : 4;
        for (int k = 0; k < n; ++k) {
            int col = 4 + k * (drizzle ? 6 : 5);
            int fall = (step + k * 3) % 10;
            int len = drizzle ? 2 : 3, yy = top + fall;
            if (storm && k == 2) continue;
            WR(col - fall / 3, yy, 1, len, FL_RGB(90, 170, 255));
            WR(col - fall / 3, yy + len, 1, 1, FL_RGB(170, 214, 255));
        }
    }
    if (snow)
        for (int k = 0; k < 3; ++k) {
            int fall = (step / 2 + k * 4) % 11;
            int fx = 5 + k * 6 + ((((step / 4 + k) & 2) != 0) ? 1 : 0);
            int fy = top + 1 + fall;
            WR(fx - 1, fy, 3, 1, FL_TEXT);
            WR(fx, fy - 1, 1, 3, FL_TEXT);
        }
    flip_wx_sprite(snow ? &WX_NUVEM : &WX_NUVEM_ESCURA, x + (2 + dx) * sc, y, sc, 0);
    if (storm && step % 24 < 3) flip_wx_sprite(&WX_RAIO, x + 12 * sc, y + 13 * sc, sc, 0);
    #undef WR
}

void flip_weather_icon_draw(int x, int y, int scale, int code, bool day, uint16_t step)
{
    flip_wx_icon(x, y, scale, code, day, step);
}

/* ---- time-driven flap: 280 ms fall + 90 ms bounce (original timing) ---- */
#define FL_T_FALL 280u
#define FL_T_BOUNCE 90u
#define FL_T_TOTAL (FL_T_FALL + FL_T_BOUNCE)

static bool s_initialized;
static int s_shown_h = -2, s_shown_m = -2;
static bool s_anim_active;
static uint32_t s_anim_start, s_frame_t;
static int s_old_h, s_old_m, s_new_h, s_new_m;
static uint16_t s_wx_drawn_step = 0xFFFF;

static float flap_angle(uint32_t t)
{
    float tf = (float)t;
    if (tf < (float)FL_T_FALL) {
        float u = tf / (float)FL_T_FALL;
        return 180.0f * u * u;
    }
    return 180.0f - 10.0f * sinf(FL_PI * (tf - (float)FL_T_FALL) / (float)FL_T_BOUNCE);
}

bool flip_face_animating(void)
{
    return s_anim_active;
}

void flip_face_leave(void)
{
    s_initialized = false;
    s_shown_h = s_shown_m = -2;
    s_anim_active = false;
    s_frame_t = 0;
    s_wx_drawn_step = 0xFFFF;
}

static const char *const FLIP_WD[I18N_LANG_COUNT][7] = {
    {"SUN", "MON", "TUE", "WED", "THU", "FRI", "SAT"},
    {"ВСК", "ПНД", "ВТР", "СРД", "ЧТВ", "ПТН", "СБТ"},
    {"SON", "MON", "DIE", "MIT", "DON", "FRE", "SAM"},
    {"DIM", "LUN", "MAR", "MER", "JEU", "VEN", "SAM"},
    {"DOM", "SEG", "TER", "QUA", "QUI", "SEX", "SÁB"},
    {"DOM", "LUN", "MAR", "MIÉ", "JUE", "VIE", "SÁB"},
    {"DOM", "LUN", "MAR", "MER", "GIO", "VEN", "SAB"},
};
static const char *const FLIP_MO[I18N_LANG_COUNT][12] = {
    {"JAN", "FEB", "MAR", "APR", "MAY", "JUN", "JUL", "AUG", "SEP", "OCT", "NOV", "DEC"},
    {"ЯНВ", "ФЕВ", "МАР", "АПР", "МАЙ", "ИЮН", "ИЮЛ", "АВГ", "СЕН", "ОКТ", "НОЯ", "ДЕК"},
    {"JAN", "FEB", "MÄR", "APR", "MAI", "JUN", "JUL", "AUG", "SEP", "OKT", "NOV", "DEZ"},
    {"JAN", "FÉV", "MAR", "AVR", "MAI", "JUN", "JUI", "AOÛ", "SEP", "OCT", "NOV", "DÉC"},
    {"JAN", "FEV", "MAR", "ABR", "MAI", "JUN", "JUL", "AGO", "SET", "OUT", "NOV", "DEZ"},
    {"ENE", "FEB", "MAR", "ABR", "MAY", "JUN", "JUL", "AGO", "SEP", "OCT", "NOV", "DIC"},
    {"GEN", "FEB", "MAR", "APR", "MAG", "GIU", "LUG", "AGO", "SET", "OTT", "NOV", "DIC"},
};

void flip_face_render(time_t now, int band_y)
{
    s_band_y = band_y;
    bool valid = now > (time_t)1700000000;
    struct tm tm_now;
    localtime_r(&now, &tm_now);
    int h = valid ? tm_now.tm_hour : -1;
    if (valid && g_settings.hour12) h = h % 12 == 0 ? 12 : h % 12;
    int m = valid ? tm_now.tm_min : -1;

    if (band_y == 0) {
        uint32_t ms = fl_now_ms();
        if (s_anim_active) {
            s_frame_t = ms - s_anim_start;
            if (s_frame_t >= FL_T_TOTAL) s_anim_active = false;
        }
        if (!s_initialized) {
            s_shown_h = h; s_shown_m = m; s_initialized = true;
        } else if (!s_anim_active && (h != s_shown_h || m != s_shown_m)) {
            if (s_shown_h < 0 || s_shown_m < 0 || h < 0 || m < 0) {
                s_shown_h = h; s_shown_m = m;
            } else {
                s_old_h = s_shown_h; s_old_m = s_shown_m;
                s_new_h = h; s_new_m = m;
                s_shown_h = h; s_shown_m = m;
                s_anim_start = ms; s_frame_t = 0; s_anim_active = true;
            }
        }
    }

    unsigned lang = g_settings.language;
    if (lang >= I18N_LANG_COUNT) lang = I18N_EN;
    char date[24];
    if (valid) snprintf(date, sizeof(date), "%s %02d %s",
                        FLIP_WD[lang][tm_now.tm_wday], tm_now.tm_mday,
                        FLIP_MO[lang][tm_now.tm_mon]);
    else snprintf(date, sizeof(date), "%s", i18n_get(I18N_WAIT_TIME));
    {
        int w = display_text_width_6x8(date, 2);
        display_draw_text_6x8(120 - w / 2, 12, date, 2, FL_MUTED);
    }

    if (s_anim_active) {
        float th = flap_angle(s_frame_t);
        for (int i = 0; i < 2; ++i) {
            int cx = FL_X[i];
            int oldv = i ? s_old_m : s_old_h;
            int newv = i ? s_new_m : s_new_h;
            if (oldv == newv) { flip_static(cx, i ? s_shown_m : s_shown_h); continue; }
            if (th < 90) {
                flip_top_half(cx, oldv, newv, th);
                for (int yr = FL_HALF + 1; yr < FL_H; ++yr) fl_row(cx, yr, oldv, yr, 1, 0, 1.0f);
            } else {
                for (int yr = 0; yr < FL_HALF - 1; ++yr) fl_row(cx, yr, newv, yr, 1, 0, 1.0f);
                flip_bottom_half(cx, oldv, newv, th);
            }
            flip_hinge(cx);
        }
    } else {
        flip_static(FL_X0, s_shown_h);
        flip_static(FL_X1, s_shown_m);
    }

    /* ---- pills ---- */
    const int PL_Y = FL_Y + FL_H + 8, PL_H = 50, PL_R = 10;
    fl_fill_round_rect(FL_X0, PL_Y, FL_W, PL_H, PL_R, FL_CARD);
    fl_fill_round_rect(FL_X1, PL_Y, FL_W, PL_H, PL_R, FL_CARD);
    weather_info_t wx;
    bool wok = g_settings.weather_on && weather_get(&wx) && wx.valid;
    if (wok) {
        char t[16];
        snprintf(t, sizeof(t), "%d°", (int)lroundf(weather_display_temp(wx.temp_c)));
        bool day = valid ? (tm_now.tm_hour >= 6 && tm_now.tm_hour < 19) : true;
        uint16_t step = (uint16_t)(fl_now_ms() / 150);
        flip_wx_icon(20, PL_Y + (PL_H - 24) / 2, 1, wx.code, day, step);
        s_wx_drawn_step = step;
        /* The icon occupies the left side and the card ends at x=115.
         * Keep the whole value including "°" and a two-digit negative
         * temperature (e.g. -25°) on the card.  Four characters at scale 3
         * are 69 px wide; if an even longer value arrives, step down to
         * scale 2/1. */
        int fs = 3;
        int tw = display_text_width_6x8(t, fs);
        if (tw > 70 && fs > 1) { fs = 2; tw = display_text_width_6x8(t, fs); }
        if (tw > 70 && fs > 1) { fs = 1; tw = display_text_width_6x8(t, fs); }
        int tx = 82 - tw / 2;
        if (tx < 46) tx = 46;
        if (tx + tw > 116) tx = 116 - tw;
        display_draw_text_6x8(tx, PL_Y + PL_H / 2 - (4 * fs - 2),
                               t, fs, FL_TEXT);
    } else {
        fl_text_center(FL_X0 + FL_W / 2, PL_Y + PL_H / 2 - 4, "--", 1, FL_MUTED);
    }

    if (g_settings.focus_hide) {
        fl_text_center(FL_X1 + FL_W / 2, PL_Y + 9, i18n_get(I18N_HUMIDITY), 1, FL_MUTED);
        weather_info_t wh;
        char h[8];
        if (g_settings.weather_on && weather_get(&wh) && wh.valid)
            snprintf(h, sizeof(h), "%d%%", wh.humidity);
        else snprintf(h, sizeof(h), "--");
        fl_text_center(FL_X1 + FL_W / 2, PL_Y + 22, h, 3, FL_TEXT);
    } else {
        pomo_snapshot_t ps;
        pomodoro_snapshot(&ps);
        bool goal = ps.today_count >= g_settings.daily_goal;
        draw_tomato_rows2(goal ? TOMATE_COMEMORANDO : TOMATE_FELIZ,
                          FL_X1 + 8, PL_Y + PL_H / 2 - 16, 2);
        char f[16];
        snprintf(f, sizeof(f), "%u/%u", (unsigned)ps.today_count, (unsigned)g_settings.daily_goal);
        int fs = display_text_width_6x8(f, 3) <= 62 ? 3 : 2;
        fl_text_center(FL_X1 + 76, PL_Y + PL_H / 2 - 4 * fs + 1, f, fs,
                       goal ? FL_SHORT : FL_TEXT);
    }

    char ip[16];
    if (wifi_is_connected() && wifi_get_ip(ip, sizeof(ip))) {
        int w = display_text_width_6x8(ip, 1);
        display_draw_text_6x8(120 - w / 2, 229, ip, 1, FL_MUTED);
    }
}

bool flip_face_weather_due(void)
{
    if (!g_settings.weather_on) return false;
    weather_info_t wx;
    if (!weather_get(&wx) || !wx.valid) return false;
    uint16_t step = (uint16_t)(fl_now_ms() / 150);
    return step != s_wx_drawn_step;
}
