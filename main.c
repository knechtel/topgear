/*
 * TURBO ASFALTO - corrida arcade pseudo-3D no estilo dos jogos 16-bit
 *
 * Compilar:  make
 * Executar:  ./turbo
 *
 * Controles:
 *   Setas ........ acelerar / frear / virar
 *   Espaco ....... nitro (3 por corrida)
 *   A / Z ........ subir / descer marcha (cambio manual)
 *   P ............ pausa
 *   Esc .......... voltar ao menu / sair
 *   Controle (gamepad) tambem e suportado.
 */
#include <SDL.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

/* ------------------------------------------------------------------ */
/* Configuracao                                                        */
/* ------------------------------------------------------------------ */
#define W 400
#define H 240
#define WIN_SCALE 3
#define FPS 60
#define STEP (1.0 / FPS)

#define SEG_LEN 200.0
#define ROAD_W 2000.0f /* meia largura da pista */
#define RUMBLE_LEN 3
#define LANES 3
#define DRAW_DIST 300
#define CAM_HEIGHT 1000.0f
#define FOV 100.0f
#define MAX_SEGS 8000
#define NUM_CARS 8
#define LAPS 3

#define MAX_SPEED ((float)(SEG_LEN * 60.0))
#define ACCEL (MAX_SPEED / 6.0f)
#define BRAKE (MAX_SPEED)
#define DECEL (MAX_SPEED / 5.0f)
#define OFFROAD_DECEL (MAX_SPEED / 2.0f)
#define OFFROAD_LIMIT (MAX_SPEED / 4.0f)
#define CAR_W 500.0f
#define CAR_HALF (CAR_W / ROAD_W / 2.0f)
#define CAR_LEN 400.0
#define FUEL_RATE 1.6f
#define KMH_FACTOR 280.0f

#define RGB(r, g, b) (0xFF000000u | ((uint32_t)(r) << 16) | ((uint32_t)(g) << 8) | (uint32_t)(b))
#define WHITE RGB(255, 255, 255)
#define BLACK RGB(0, 0, 0)
#define YELLOW RGB(255, 220, 40)

static uint32_t fb[W * H];

/* ------------------------------------------------------------------ */
/* Utilitarios de cor                                                  */
/* ------------------------------------------------------------------ */
static uint32_t lerpC(uint32_t a, uint32_t b, float t)
{
    if (t <= 0) return a;
    if (t >= 1) return b;
    int ar = (a >> 16) & 255, ag = (a >> 8) & 255, ab = a & 255;
    int br = (b >> 16) & 255, bg = (b >> 8) & 255, bb = b & 255;
    return RGB(ar + (int)((br - ar) * t), ag + (int)((bg - ag) * t), ab + (int)((bb - ab) * t));
}

static uint32_t shade(uint32_t c, float f)
{
    int r = (int)(((c >> 16) & 255) * f), g = (int)(((c >> 8) & 255) * f), b = (int)((c & 255) * f);
    if (r > 255) r = 255;
    if (g > 255) g = 255;
    if (b > 255) b = 255;
    return RGB(r, g, b);
}

static uint32_t hash32(uint32_t x)
{
    x ^= x >> 16; x *= 0x7feb352du;
    x ^= x >> 15; x *= 0x846ca68bu;
    x ^= x >> 16;
    return x;
}

static uint32_t rngState = 1;
static float frand(void)
{
    rngState = rngState * 1664525u + 1013904223u;
    return (rngState >> 8) / 16777216.0f;
}

/* ------------------------------------------------------------------ */
/* Primitivas de desenho no framebuffer                                */
/* ------------------------------------------------------------------ */
static void fillRect(int x, int y, int w, int h, uint32_t c)
{
    int x0 = x < 0 ? 0 : x, y0 = y < 0 ? 0 : y;
    int x1 = x + w > W ? W : x + w, y1 = y + h > H ? H : y + h;
    for (int j = y0; j < y1; j++)
        for (int i = x0; i < x1; i++) fb[j * W + i] = c;
}

static void darkenRect(int x, int y, int w, int h, float f)
{
    int x0 = x < 0 ? 0 : x, y0 = y < 0 ? 0 : y;
    int x1 = x + w > W ? W : x + w, y1 = y + h > H ? H : y + h;
    for (int j = y0; j < y1; j++)
        for (int i = x0; i < x1; i++) fb[j * W + i] = shade(fb[j * W + i], f);
}

static void fillCircle(float cx, float cy, float r, uint32_t c)
{
    for (int y = (int)(cy - r); y <= (int)(cy + r); y++)
        for (int x = (int)(cx - r); x <= (int)(cx + r); x++)
            if (x >= 0 && x < W && y >= 0 && y < H && (x - cx) * (x - cx) + (y - cy) * (y - cy) <= r * r)
                fb[y * W + x] = c;
}

/* Trapezio horizontal: base (y1) e topo (y2), y1 > y2. Linhas >= clip sao ocultas. */
static void fillTrap(float xl1, float xr1, float y1, float xl2, float xr2, float y2, uint32_t c, float clip)
{
    if (y1 <= y2) return;
    float ybot = y1 < clip ? y1 : clip;
    int ys = (int)ceilf(y2), ye = (int)ceilf(ybot);
    if (ys < 0) ys = 0;
    if (ye > H) ye = H;
    float inv = 1.0f / (y1 - y2);
    for (int y = ys; y < ye; y++) {
        float t = (y - y2) * inv;
        float xl = xl2 + (xl1 - xl2) * t, xr = xr2 + (xr1 - xr2) * t;
        int a = (int)ceilf(xl), b = (int)ceilf(xr);
        if (a < 0) a = 0;
        if (b > W) b = W;
        uint32_t *row = fb + y * W;
        for (int x = a; x < b; x++) row[x] = c;
    }
}

/* ------------------------------------------------------------------ */
/* Fonte bitmap 5x7                                                    */
/* ------------------------------------------------------------------ */
static const char *FONT_CHARS = "0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ:./-!'<>(),";
static const uint8_t FONT[][7] = {
    {0x0E,0x11,0x13,0x15,0x19,0x11,0x0E}, {0x04,0x0C,0x04,0x04,0x04,0x04,0x0E},
    {0x0E,0x11,0x01,0x02,0x04,0x08,0x1F}, {0x1F,0x02,0x04,0x02,0x01,0x11,0x0E},
    {0x02,0x06,0x0A,0x12,0x1F,0x02,0x02}, {0x1F,0x10,0x1E,0x01,0x01,0x11,0x0E},
    {0x06,0x08,0x10,0x1E,0x11,0x11,0x0E}, {0x1F,0x01,0x02,0x04,0x08,0x08,0x08},
    {0x0E,0x11,0x11,0x0E,0x11,0x11,0x0E}, {0x0E,0x11,0x11,0x0F,0x01,0x02,0x0C},
    {0x0E,0x11,0x11,0x1F,0x11,0x11,0x11}, {0x1E,0x11,0x11,0x1E,0x11,0x11,0x1E},
    {0x0E,0x11,0x10,0x10,0x10,0x11,0x0E}, {0x1C,0x12,0x11,0x11,0x11,0x12,0x1C},
    {0x1F,0x10,0x10,0x1E,0x10,0x10,0x1F}, {0x1F,0x10,0x10,0x1E,0x10,0x10,0x10},
    {0x0E,0x11,0x10,0x17,0x11,0x11,0x0F}, {0x11,0x11,0x11,0x1F,0x11,0x11,0x11},
    {0x0E,0x04,0x04,0x04,0x04,0x04,0x0E}, {0x07,0x02,0x02,0x02,0x02,0x12,0x0C},
    {0x11,0x12,0x14,0x18,0x14,0x12,0x11}, {0x10,0x10,0x10,0x10,0x10,0x10,0x1F},
    {0x11,0x1B,0x15,0x15,0x11,0x11,0x11}, {0x11,0x11,0x19,0x15,0x13,0x11,0x11},
    {0x0E,0x11,0x11,0x11,0x11,0x11,0x0E}, {0x1E,0x11,0x11,0x1E,0x10,0x10,0x10},
    {0x0E,0x11,0x11,0x11,0x15,0x12,0x0D}, {0x1E,0x11,0x11,0x1E,0x14,0x12,0x11},
    {0x0F,0x10,0x10,0x0E,0x01,0x01,0x1E}, {0x1F,0x04,0x04,0x04,0x04,0x04,0x04},
    {0x11,0x11,0x11,0x11,0x11,0x11,0x0E}, {0x11,0x11,0x11,0x11,0x11,0x0A,0x04},
    {0x11,0x11,0x11,0x15,0x15,0x15,0x0A}, {0x11,0x11,0x0A,0x04,0x0A,0x11,0x11},
    {0x11,0x11,0x11,0x0A,0x04,0x04,0x04}, {0x1F,0x01,0x02,0x04,0x08,0x10,0x1F},
    {0x00,0x0C,0x0C,0x00,0x0C,0x0C,0x00}, {0x00,0x00,0x00,0x00,0x00,0x0C,0x0C},
    {0x01,0x01,0x02,0x04,0x08,0x10,0x10}, {0x00,0x00,0x00,0x1F,0x00,0x00,0x00},
    {0x04,0x04,0x04,0x04,0x04,0x00,0x04}, {0x04,0x04,0x08,0x00,0x00,0x00,0x00},
    {0x02,0x04,0x08,0x10,0x08,0x04,0x02}, {0x08,0x04,0x02,0x01,0x02,0x04,0x08},
    {0x02,0x04,0x08,0x08,0x08,0x04,0x02}, {0x08,0x04,0x02,0x02,0x02,0x04,0x08},
    {0x00,0x00,0x00,0x00,0x0C,0x04,0x08},
};

static int glyphIndex(char c)
{
    if (!c) return -1;
    const char *p = strchr(FONT_CHARS, toupper((unsigned char)c));
    return p ? (int)(p - FONT_CHARS) : -1;
}

static int textW(const char *s, int sc) { int n = (int)strlen(s); return n ? n * 6 * sc - sc : 0; }

static void drawText(int x, int y, const char *s, uint32_t c, int sc)
{
    for (; *s; s++, x += 6 * sc) {
        int g = glyphIndex(*s);
        if (g < 0) continue;
        for (int r = 0; r < 7; r++)
            for (int col = 0; col < 5; col++)
                if ((FONT[g][r] >> (4 - col)) & 1) fillRect(x + col * sc, y + r * sc, sc, sc, c);
    }
}

static void drawTextS(int x, int y, const char *s, uint32_t c, int sc)
{
    drawText(x + (sc > 1 ? sc / 2 + 1 : 1), y + (sc > 1 ? sc / 2 + 1 : 1), s, BLACK, sc);
    drawText(x, y, s, c, sc);
}

static void drawTextC(int y, const char *s, uint32_t c, int sc) { drawTextS((W - textW(s, sc)) / 2, y, s, c, sc); }

/* ------------------------------------------------------------------ */
/* Sprites gerados proceduralmente                                     */
/* ------------------------------------------------------------------ */
typedef struct {
    int w, h;
    uint32_t *px;
    float worldW; /* largura no mundo (unidades da pista) */
    int solid;    /* colide com o carro? */
} Sprite;

enum {
    SP_PALM, SP_BUSH, SP_TREE, SP_CACTUS, SP_ROCK, SP_PINE, SP_BUILD1, SP_BUILD2,
    SP_LAMP, SP_BILLBOARD, SP_ARROW_L, SP_ARROW_R, SP_PIT, SP_START, SP_COUNT
};
static Sprite sprites[SP_COUNT];
static Sprite carSpr[NUM_CARS][3];

static Sprite newSprite(int w, int h, float worldW, int solid)
{
    Sprite s = { w, h, calloc((size_t)w * h, sizeof(uint32_t)), worldW, solid };
    return s;
}

static void sPut(Sprite *s, int x, int y, uint32_t c)
{
    if (x >= 0 && y >= 0 && x < s->w && y < s->h) s->px[y * s->w + x] = c;
}

static void sRect(Sprite *s, int x, int y, int w, int h, uint32_t c)
{
    for (int j = y; j < y + h; j++)
        for (int i = x; i < x + w; i++) sPut(s, i, j, c);
}

static void sEllipse(Sprite *s, float cx, float cy, float rx, float ry, uint32_t c)
{
    for (int y = (int)(cy - ry - 1); y <= (int)(cy + ry + 1); y++)
        for (int x = (int)(cx - rx - 1); x <= (int)(cx + rx + 1); x++) {
            float dx = (x + 0.5f - cx) / rx, dy = (y + 0.5f - cy) / ry;
            if (dx * dx + dy * dy <= 1.0f) sPut(s, x, y, c);
        }
}

static void sCircle(Sprite *s, float cx, float cy, float r, uint32_t c) { sEllipse(s, cx, cy, r, r, c); }

static void sTri(Sprite *s, float x0, float y0, float x1, float y1, float x2, float y2, uint32_t c)
{
    int minx = (int)fminf(x0, fminf(x1, x2)), maxx = (int)fmaxf(x0, fmaxf(x1, x2));
    int miny = (int)fminf(y0, fminf(y1, y2)), maxy = (int)fmaxf(y0, fmaxf(y1, y2));
    float d = (y1 - y2) * (x0 - x2) + (x2 - x1) * (y0 - y2);
    if (fabsf(d) < 1e-6f) return;
    for (int y = miny; y <= maxy; y++)
        for (int x = minx; x <= maxx; x++) {
            float px = x + 0.5f, py = y + 0.5f;
            float a = ((y1 - y2) * (px - x2) + (x2 - x1) * (py - y2)) / d;
            float b = ((y2 - y0) * (px - x2) + (x0 - x2) * (py - y2)) / d;
            if (a >= 0 && b >= 0 && a + b <= 1) sPut(s, x, y, c);
        }
}

static void sLine(Sprite *s, float x0, float y0, float x1, float y1, float r, uint32_t c)
{
    int steps = (int)(fmaxf(fabsf(x1 - x0), fabsf(y1 - y0)) * 2) + 1;
    for (int i = 0; i <= steps; i++) {
        float t = (float)i / steps;
        sCircle(s, x0 + (x1 - x0) * t, y0 + (y1 - y0) * t, r, c);
    }
}

static void sBezier(Sprite *s, float x0, float y0, float cx, float cy, float x1, float y1, float r, uint32_t c)
{
    for (int i = 0; i <= 40; i++) {
        float t = i / 40.0f, u = 1 - t;
        sCircle(s, u * u * x0 + 2 * u * t * cx + t * t * x1, u * u * y0 + 2 * u * t * cy + t * t * y1, r, c);
    }
}

static void sText(Sprite *s, int x, int y, const char *t, uint32_t c)
{
    for (; *t; t++, x += 6) {
        int g = glyphIndex(*t);
        if (g < 0) continue;
        for (int r = 0; r < 7; r++)
            for (int col = 0; col < 5; col++)
                if ((FONT[g][r] >> (4 - col)) & 1) sPut(s, x + col, y + r, c);
    }
}

static void makeCar(Sprite *s, uint32_t body, int turn)
{
    *s = newSprite(48, 28, CAR_W, 1);
    uint32_t dark = shade(body, 0.6f), light = shade(body, 1.35f);
    uint32_t tire = RGB(25, 25, 28), blk = RGB(15, 15, 18);
    int o = turn * 2;
    sRect(s, 1, 25, 46, 3, RGB(35, 35, 38));           /* sombra */
    sRect(s, 2 - o / 2, 16, 8, 11, tire);              /* pneus */
    sRect(s, 38 - o / 2, 16, 8, 11, tire);
    sRect(s, 4, 13, 40, 10, body);                     /* carroceria */
    sRect(s, 4, 13, 40, 1, light);
    sRect(s, 4, 21, 40, 3, dark);                      /* para-choque */
    sRect(s, 11 + o, 4, 26, 10, body);                 /* cabine */
    sRect(s, 11 + o, 4, 26, 1, light);
    sRect(s, 13 + o, 6, 22, 6, RGB(35, 55, 85));       /* vidro traseiro */
    sRect(s, 14 + o, 7, 7, 1, RGB(130, 160, 200));
    sRect(s, 3, 9, 42, 3, dark);                       /* aerofolio */
    sRect(s, 8, 12, 3, 2, blk);
    sRect(s, 37, 12, 3, 2, blk);
    sRect(s, 6, 15, 7, 3, RGB(230, 30, 30));           /* lanternas */
    sRect(s, 35, 15, 7, 3, RGB(230, 30, 30));
    sRect(s, 7, 15, 2, 1, RGB(255, 160, 160));
    sRect(s, 36, 15, 2, 1, RGB(255, 160, 160));
    sRect(s, 20, 18, 8, 3, RGB(230, 230, 230));        /* placa */
    sRect(s, 14, 24, 3, 2, RGB(100, 100, 100));        /* escapamentos */
    sRect(s, 31, 24, 3, 2, RGB(100, 100, 100));
}

static void makeSprites(void)
{
    static const uint32_t carColors[NUM_CARS] = {
        RGB(215, 30, 40), RGB(40, 90, 220), RGB(245, 200, 30), RGB(40, 170, 70),
        RGB(235, 235, 235), RGB(150, 60, 200), RGB(250, 130, 30), RGB(40, 200, 210)
    };
    for (int i = 0; i < NUM_CARS; i++)
        for (int t = 0; t < 3; t++) makeCar(&carSpr[i][t], carColors[i], t - 1);

    uint32_t brown = RGB(120, 80, 40), dbrown = RGB(90, 60, 30);
    uint32_t dg = RGB(20, 100, 30), mg = RGB(40, 140, 45), lg = RGB(90, 190, 80);
    Sprite *s;

    /* palmeira */
    s = &sprites[SP_PALM]; *s = newSprite(48, 72, 1700, 1);
    for (int i = 0; i < 57; i++) {
        float t = i / 56.0f;
        sRect(s, (int)(21 + 7 * t * t), 71 - i, 5, 1, (i / 4) % 2 ? brown : dbrown);
    }
    {
        float ex[6] = { 3, 8, 28, 45, 46, 14 }, ey[6] = { 30, 8, 1, 7, 30, 34 };
        float cxs[6] = { 12, 14, 28, 40, 42, 20 }, cys[6] = { 8, 0, -4, 0, 10, 14 };
        for (int k = 0; k < 6; k++) sBezier(s, 28, 15, cxs[k], cys[k], ex[k], ey[k], 2.2f, dg);
        for (int k = 0; k < 6; k++) sBezier(s, 28, 15, cxs[k], cys[k], ex[k], ey[k], 0.9f, mg);
        sCircle(s, 26, 18, 2.5f, dbrown);
        sCircle(s, 31, 18, 2.5f, brown);
    }

    /* arbusto (nao solido) */
    s = &sprites[SP_BUSH]; *s = newSprite(36, 20, 900, 0);
    sEllipse(s, 18, 13, 17, 7, dg);
    sEllipse(s, 12, 10, 8, 6, mg);
    sEllipse(s, 24, 9, 9, 6, mg);
    sCircle(s, 10, 8, 3, lg);

    /* arvore */
    s = &sprites[SP_TREE]; *s = newSprite(40, 56, 1500, 1);
    sRect(s, 17, 36, 6, 20, brown);
    sCircle(s, 20, 22, 15, dg);
    sCircle(s, 11, 30, 10, dg);
    sCircle(s, 29, 30, 10, dg);
    sCircle(s, 17, 17, 8, mg);
    sCircle(s, 25, 24, 7, mg);
    sCircle(s, 14, 13, 4, lg);

    /* cacto */
    s = &sprites[SP_CACTUS]; *s = newSprite(28, 56, 700, 1);
    {
        uint32_t cg = RGB(50, 140, 60), cl = RGB(100, 180, 90);
        sRect(s, 11, 6, 7, 50, cg); sCircle(s, 14.5f, 6, 3.5f, cg);
        sRect(s, 3, 18, 5, 14, cg); sCircle(s, 5.5f, 18, 2.5f, cg); sRect(s, 3, 30, 10, 4, cg);
        sRect(s, 21, 12, 5, 14, cg); sCircle(s, 23.5f, 12, 2.5f, cg); sRect(s, 16, 24, 10, 4, cg);
        sRect(s, 13, 8, 1, 46, cl); sRect(s, 4, 19, 1, 12, cl); sRect(s, 22, 13, 1, 12, cl);
    }

    /* rocha */
    s = &sprites[SP_ROCK]; *s = newSprite(44, 26, 1300, 1);
    sEllipse(s, 22, 16, 21, 10, RGB(120, 110, 105));
    sEllipse(s, 18, 12, 13, 7, RGB(160, 150, 140));
    sEllipse(s, 28, 22, 12, 4, RGB(85, 78, 75));

    /* pinheiro com neve */
    s = &sprites[SP_PINE]; *s = newSprite(36, 72, 1400, 1);
    {
        uint32_t pg = RGB(20, 80, 50), sn = RGB(245, 248, 255);
        sRect(s, 16, 58, 5, 14, dbrown);
        sTri(s, 18, 2, 6, 26, 30, 26, pg);
        sTri(s, 18, 14, 3, 42, 33, 42, pg);
        sTri(s, 18, 28, 0, 60, 36, 60, pg);
        sTri(s, 18, 2, 13, 11, 23, 11, sn);
        sRect(s, 6, 25, 24, 2, sn);
        sRect(s, 3, 41, 30, 2, sn);
        sRect(s, 0, 59, 36, 2, sn);
    }

    /* predios */
    rngState = 12345;
    s = &sprites[SP_BUILD1]; *s = newSprite(50, 110, 3600, 1);
    sRect(s, 0, 0, 50, 110, RGB(50, 55, 75));
    sRect(s, 0, 0, 50, 4, RGB(35, 38, 55));
    for (int wy = 8; wy < 98; wy += 8)
        for (int wx = 4; wx < 46; wx += 8)
            sRect(s, wx, wy, 5, 5, frand() < 0.45f ? RGB(250, 220, 120) : RGB(30, 35, 50));
    sRect(s, 20, 100, 10, 10, RGB(200, 180, 100));

    s = &sprites[SP_BUILD2]; *s = newSprite(44, 140, 3200, 1);
    sRect(s, 0, 0, 44, 140, RGB(70, 45, 60));
    sRect(s, 0, 0, 44, 3, RGB(200, 40, 40));
    for (int wy = 8; wy < 130; wy += 9)
        for (int wx = 4; wx < 40; wx += 7)
            sRect(s, wx, wy, 4, 6, frand() < 0.4f ? RGB(200, 230, 255) : RGB(35, 25, 40));

    /* poste */
    s = &sprites[SP_LAMP]; *s = newSprite(14, 70, 600, 1);
    sRect(s, 6, 10, 2, 60, RGB(90, 90, 100));
    sRect(s, 2, 8, 10, 2, RGB(90, 90, 100));
    sCircle(s, 3.5f, 12.5f, 3.5f, RGB(255, 250, 200));
    sRect(s, 1, 10, 5, 3, RGB(255, 255, 230));
    sRect(s, 4, 66, 6, 4, RGB(70, 70, 80));

    /* outdoor */
    s = &sprites[SP_BILLBOARD]; *s = newSprite(64, 44, 2600, 1);
    sRect(s, 10, 26, 4, 18, RGB(110, 110, 110));
    sRect(s, 50, 26, 4, 18, RGB(110, 110, 110));
    sRect(s, 0, 0, 64, 28, RGB(200, 30, 40));
    sRect(s, 0, 0, 64, 2, WHITE); sRect(s, 0, 26, 64, 2, WHITE);
    sRect(s, 0, 0, 2, 28, WHITE); sRect(s, 62, 0, 2, 28, WHITE);
    sText(s, 18, 5, "TURBO", WHITE);
    sText(s, 12, 16, "ASFALTO", YELLOW);

    /* placas de curva */
    for (int k = 0; k < 2; k++) {
        s = &sprites[k == 0 ? SP_ARROW_L : SP_ARROW_R]; *s = newSprite(32, 34, 900, 1);
        sRect(s, 14, 20, 4, 14, RGB(110, 110, 110));
        sRect(s, 0, 0, 32, 22, RGB(250, 210, 40));
        sRect(s, 0, 0, 32, 1, BLACK); sRect(s, 0, 21, 32, 1, BLACK);
        sRect(s, 0, 0, 1, 22, BLACK); sRect(s, 31, 0, 1, 22, BLACK);
        for (int c = 0; c < 2; c++) {
            float ax = 7 + c * 10, bx = 15 + c * 10;
            if (k == 0) { ax = 31 - ax; bx = 31 - bx; }
            sLine(s, ax, 4, bx, 11, 1.4f, BLACK);
            sLine(s, bx, 11, ax, 18, 1.4f, BLACK);
        }
    }

    /* placa de pit */
    s = &sprites[SP_PIT]; *s = newSprite(48, 40, 1800, 1);
    sRect(s, 8, 24, 4, 16, RGB(110, 110, 110));
    sRect(s, 36, 24, 4, 16, RGB(110, 110, 110));
    sRect(s, 0, 0, 48, 26, RGB(30, 80, 200));
    sRect(s, 0, 0, 48, 2, WHITE); sRect(s, 0, 24, 48, 2, WHITE);
    sRect(s, 0, 0, 2, 26, WHITE); sRect(s, 46, 0, 2, 26, WHITE);
    sText(s, 15, 4, "PIT", WHITE);
    sText(s, 15, 14, ">>>", YELLOW);

    /* placa de largada */
    s = &sprites[SP_START]; *s = newSprite(60, 40, 2000, 1);
    sRect(s, 6, 24, 4, 16, RGB(110, 110, 110));
    sRect(s, 50, 24, 4, 16, RGB(110, 110, 110));
    for (int i = 0; i < 15; i++)
        for (int j = 0; j < 2; j++) sRect(s, i * 4, j * 4, 4, 4, ((i + j) % 2) ? BLACK : WHITE);
    sRect(s, 0, 8, 60, 16, WHITE);
    sText(s, 9, 12, "LARGADA", BLACK);
}

static void drawSprite(const Sprite *sp, float x, float y, float scale, float ox, float oy,
                       float clip, float fog, uint32_t fogC)
{
    float dw = sp->worldW * scale * W / 2, dh = dw * sp->h / sp->w;
    if (dw < 1 || dw > W * 4) return;
    float left = x + dw * ox, top = y + dh * oy;
    int y0 = (int)ceilf(top), y1 = (int)ceilf(fminf(top + dh, clip));
    if (y0 < 0) y0 = 0;
    if (y1 > H) y1 = H;
    int xs = (int)ceilf(left), xe = (int)ceilf(left + dw);
    if (xs < 0) xs = 0;
    if (xe > W) xe = W;
    if (y0 >= y1 || xs >= xe) return;
    float sx = sp->w / dw, sy = sp->h / dh;
    int doFog = fog < 0.99f;
    for (int py = y0; py < y1; py++) {
        int ty = (int)((py - top) * sy);
        if (ty < 0) ty = 0;
        if (ty >= sp->h) ty = sp->h - 1;
        const uint32_t *srow = sp->px + ty * sp->w;
        uint32_t *drow = fb + py * W;
        for (int px = xs; px < xe; px++) {
            int tx = (int)((px - left) * sx);
            if (tx < 0) tx = 0;
            if (tx >= sp->w) tx = sp->w - 1;
            uint32_t c = srow[tx];
            if (!(c >> 24)) continue;
            drow[px] = doFog ? lerpC(fogC, c, fog) : c;
        }
    }
}

/* ------------------------------------------------------------------ */
/* Pistas                                                              */
/* ------------------------------------------------------------------ */
typedef struct { float x, y, z, cx, cy, cz, sx, sy, sw, scale; } Pt;

typedef struct {
    int index;
    Pt p1, p2;
    float curve;
    int sprite, sprite2;
    float spriteOff, spriteOff2;
    float clip, fog;
    int looped, visible;
} Segment;

typedef struct { int len; float curve, hill; } Sec;

typedef struct {
    const char *name;
    const Sec *secs;
    int nsecs;
    uint32_t skyTop, skyBot, far, near, groundFar;
    uint32_t grassL, grassD, rumbleL, rumbleD, roadL, roadD, lane, fog;
    float fogDensity, centrifugal;
    int bg; /* 0 costa, 1 deserto, 2 neve, 3 cidade */
    int night;
    int decor[4], ndecor;
} TrackDef;

static const Sec trk0[] = {
    {25,0,0},{25,0,20},{25,-2,0},{30,3,-20},{20,0,0},{25,4,30},{25,-4,-10},{40,0,-20},
    {25,-6,0},{20,0,20},{25,2,20},{30,5,-40},{40,0,0},{25,-3,10},{25,3,-10},{30,0,30},
    {25,-5,0},{30,0,-30},{20,4,0},{20,-4,0},{30,0,0}
};
static const Sec trk1[] = {
    {40,0,0},{30,2,0},{50,0,10},{30,-3,0},{20,0,-10},{30,5,0},{60,0,0},{25,-2,20},
    {25,-6,-20},{40,0,0},{30,3,0},{30,-3,0},{50,0,15},{25,6,-15},{40,0,0},{30,-4,0},{30,0,0}
};
static const Sec trk2[] = {
    {30,0,0},{20,-3,30},{20,3,30},{25,0,-40},{20,5,20},{20,-5,-20},{30,0,40},{25,4,0},
    {25,-6,-30},{20,2,-20},{30,0,30},{20,-4,20},{20,6,-30},{30,0,-20},{25,-3,40},{25,3,-40},
    {20,-5,0},{30,0,20},{20,4,-10},{30,0,0}
};
static const Sec trk3[] = {
    {40,0,0},{12,6,0},{30,0,0},{12,-6,0},{25,0,10},{15,5,-10},{15,-5,0},{40,0,0},
    {12,-6,0},{20,0,20},{12,6,-20},{30,0,0},{15,4,0},{15,-4,0},{12,6,0},{40,0,0},
    {12,-6,0},{30,0,0},{15,5,0},{20,0,0}
};

#define NSEC(a) ((int)(sizeof(a) / sizeof(a[0])))
static const TrackDef tracks[4] = {
    { "COSTA AZUL", trk0, NSEC(trk0),
      RGB(40,110,220), RGB(160,205,250), RGB(90,140,170), RGB(40,140,60), RGB(40,120,170),
      RGB(20,170,30), RGB(10,150,25), RGB(210,30,30), RGB(240,240,240),
      RGB(110,110,116), RGB(100,100,106), RGB(235,235,235), RGB(170,210,250),
      4.0f, 0.30f, 0, 0, { SP_PALM, SP_PALM, SP_BUSH, SP_TREE }, 4 },
    { "DESERTO RUBRO", trk1, NSEC(trk1),
      RGB(230,120,50), RGB(250,210,140), RGB(170,80,50), RGB(210,150,90), RGB(210,160,100),
      RGB(232,182,112), RGB(215,165,95), RGB(180,40,30), RGB(240,220,180),
      RGB(120,110,105), RGB(110,100,95), RGB(250,230,120), RGB(250,210,150),
      3.5f, 0.30f, 1, 0, { SP_CACTUS, SP_ROCK, SP_CACTUS, SP_CACTUS }, 4 },
    { "VALE NEVADO", trk2, NSEC(trk2),
      RGB(120,150,200), RGB(220,230,245), RGB(110,120,150), RGB(50,90,70), RGB(220,225,235),
      RGB(240,245,250), RGB(220,228,240), RGB(30,60,160), RGB(240,240,240),
      RGB(105,110,120), RGB(95,100,112), RGB(250,250,250), RGB(225,232,245),
      6.0f, 0.34f, 2, 0, { SP_PINE, SP_PINE, SP_ROCK, SP_PINE }, 4 },
    { "CIDADE NOTURNA", trk3, NSEC(trk3),
      RGB(5,5,25), RGB(40,30,80), RGB(25,25,50), RGB(15,15,30), RGB(20,20,30),
      RGB(45,45,55), RGB(38,38,48), RGB(200,180,40), RGB(40,40,40),
      RGB(60,60,70), RGB(55,55,65), RGB(220,220,120), RGB(20,18,45),
      5.0f, 0.32f, 3, 1, { SP_BUILD1, SP_BUILD2, SP_BUILD1, SP_BUILD2 }, 4 },
};

static Segment segs[MAX_SEGS];
static int segCount;
static double trackLen;
static int pitStart, pitEnd;
static const TrackDef *track = &tracks[0];

static float lastY(void) { return segCount ? segs[segCount - 1].p2.y : 0; }

static void addSegment(float curve, float y)
{
    if (segCount >= MAX_SEGS) return;
    Segment *s = &segs[segCount];
    memset(s, 0, sizeof *s);
    s->index = segCount;
    s->p1.y = lastY();
    s->p1.z = (float)(segCount * SEG_LEN);
    s->p2.y = y;
    s->p2.z = (float)((segCount + 1) * SEG_LEN);
    s->curve = curve;
    s->sprite = s->sprite2 = -1;
    segCount++;
}

static float easeIn(float a, float b, float p) { return a + (b - a) * p * p; }
static float easeInOut(float a, float b, float p) { return a + (b - a) * (float)((-cos(p * M_PI) / 2) + 0.5); }

static void addRoad(int enter, int hold, int leave, float curve, float dy)
{
    float startY = lastY(), endY = startY + dy * (float)SEG_LEN;
    float total = (float)(enter + hold + leave);
    for (int n = 0; n < enter; n++) addSegment(easeIn(0, curve, (float)n / enter), easeInOut(startY, endY, n / total));
    for (int n = 0; n < hold; n++) addSegment(curve, easeInOut(startY, endY, (enter + n) / total));
    for (int n = 0; n < leave; n++)
        addSegment(easeInOut(curve, 0, (float)n / leave), easeInOut(startY, endY, (enter + hold + n) / total));
}

static void putSprite(int i, int id, float off)
{
    if (i < 0 || i >= segCount) return;
    Segment *s = &segs[i];
    if (s->sprite < 0) { s->sprite = id; s->spriteOff = off; }
    else if (s->sprite2 < 0) { s->sprite2 = id; s->spriteOff2 = off; }
}

static int isPit(int i) { return i >= pitStart && i < pitEnd; }

static void buildTrack(int ti)
{
    track = &tracks[ti];
    segCount = 0;
    addRoad(20, 20, 20, 0, 0);
    for (int k = 0; k < track->nsecs; k++) {
        const Sec *s = &track->secs[k];
        addRoad(s->len, s->len, s->len, s->curve, s->hill);
    }
    addRoad(40, 40, 40, 0, -lastY() / (float)SEG_LEN);
    addRoad(30, 40, 30, 0, 0);
    trackLen = segCount * SEG_LEN;
    pitStart = segCount - 95;
    pitEnd = segCount - 4;

    rngState = 777u + (uint32_t)ti * 31u;
    putSprite(2, SP_START, -1.25f);
    putSprite(2, SP_START, 1.25f);
    putSprite(pitStart - 6, SP_PIT, 1.3f);
    putSprite(pitStart - 30, SP_PIT, 1.3f);

    /* placas avisando curvas fortes, do lado de fora da curva */
    for (int i = 0; i + 20 < segCount; i++) {
        float c0 = segs[i + 20].curve, cp = segs[i + 19].curve;
        if (fabsf(c0) >= 3.5f && fabsf(cp) < 3.5f) {
            for (int k = 0; k < 3; k++) {
                if (c0 > 0) putSprite(i + k * 5, SP_ARROW_R, -1.25f);
                else putSprite(i + k * 5, SP_ARROW_L, 1.25f);
            }
        }
    }
    for (int i = 110; i < segCount - 120; i += 220) putSprite(i, SP_BILLBOARD, ((i / 220) % 2) ? -1.6f : 1.6f);
    if (track->bg == 3)
        for (int i = 6; i < segCount; i += 10) { putSprite(i, SP_LAMP, -1.15f); putSprite(i, SP_LAMP, 1.15f); }

    for (int i = 8; i < segCount; i++) {
        if (i % 5 == 0 && frand() < 0.85f)
            putSprite(i, track->decor[(int)(frand() * track->ndecor)], -(1.35f + frand() * 2.5f));
        if (i % 5 == 2 && frand() < 0.85f)
            putSprite(i, track->decor[(int)(frand() * track->ndecor)], 1.35f + frand() * 2.5f);
    }
}

static Segment *findSeg(double z)
{
    int i = (int)floor(z / SEG_LEN) % segCount;
    if (i < 0) i += segCount;
    return &segs[i];
}

static double wrapL(double z)
{
    z = fmod(z, trackLen);
    if (z < 0) z += trackLen;
    return z;
}

static double diffWrap(double d)
{
    d = fmod(d, trackLen);
    if (d > trackLen / 2) d -= trackLen;
    if (d < -trackLen / 2) d += trackLen;
    return d;
}

/* ------------------------------------------------------------------ */
/* Estado do jogo                                                      */
/* ------------------------------------------------------------------ */
typedef enum { ST_MENU, ST_COUNTDOWN, ST_RACE, ST_RESULTS } State;

typedef struct {
    double dist;      /* distancia total percorrida (pode ser negativa no grid) */
    float offset;     /* posicao lateral (-1..1 = asfalto) */
    float speed, maxSpd, lane;
    int steer;
    const char *name;
    int finished;
    double finishTime;
} Car;

typedef struct { int acc, brk, left, right; } Input;

static State state = ST_MENU;
static int paused = 0;
static float camDepth;
static double playerZ;
static double position;
static float playerX;
static Car cars[NUM_CARS];
#define PL (cars[0])

static const float gearTop[6] = { 0.20f, 0.36f, 0.52f, 0.68f, 0.84f, 1.0f };
static const float gearMul[6] = { 2.2f, 1.7f, 1.35f, 1.1f, 0.9f, 0.75f };
static int gear = 0, manual = 0, nitros = 3, playerTurn = 0, playerLap = 1, pitting = 0;
static float nitroT = 0, fuel = 100, shiftT = 0, rpmDisp = 0, shake = 0;
static double raceTime = 0, lapStart = 0, bestLap = 0, lastLap = 0;
static float countdown = 0;
static int lastCount = 4;
static float skyOff = 0, farOff = 0, nearOff = 0;
static char msg[64];
static float msgT = 0;
static int curTrack = 0, difficulty = 1, menuSel = 0;
static float resultsDelay = 0;
static int finishPos = 0;
static int order[NUM_CARS];
static float animT = 0;

static void setMsg(const char *s, float t)
{
    snprintf(msg, sizeof msg, "%s", s);
    msgT = t;
}

/* ------------------------------------------------------------------ */
/* Audio sintetizado                                                   */
/* ------------------------------------------------------------------ */
static SDL_AudioDeviceID audioDev = 0;
static volatile float aRpm = 0, aVol = 0, aNoise = 0, aBeepFreq = 0, aBeepTime = 0, aCrash = 0;

static void audioCB(void *ud, Uint8 *stream, int len)
{
    (void)ud;
    int16_t *out = (int16_t *)stream;
    int n = len / 2;
    static double ph1 = 0, ph2 = 0, phb = 0;
    static float lp = 0, vol = 0, rpm = 0;
    static uint32_t seed = 1;
    for (int i = 0; i < n; i++) {
        rpm += (aRpm - rpm) * 0.0008f;
        vol += (aVol - vol) * 0.0005f;
        float f = 45 + rpm * 175;
        ph1 += f / 44100.0; if (ph1 >= 1) ph1 -= 1;
        ph2 += f * 0.5 / 44100.0; if (ph2 >= 1) ph2 -= 1;
        float wave = (float)(ph1 * 2 - 1) * 0.6f + (ph2 < 0.5 ? 0.4f : -0.4f);
        lp += (wave - lp) * 0.12f;
        float s = lp * vol;
        seed = seed * 1664525u + 1013904223u;
        float nz = ((seed >> 9) & 0xFFFF) / 32768.0f - 1.0f;
        s += nz * aNoise * 0.25f;
        if (aCrash > 0) { s += nz * aCrash * 0.7f; aCrash -= 1.0f / (44100 * 0.5f); }
        if (aBeepTime > 0) {
            phb += aBeepFreq / 44100.0; if (phb >= 1) phb -= 1;
            s += phb < 0.5 ? 0.22f : -0.22f;
            aBeepTime -= 1.0f / 44100;
        }
        if (s > 1) s = 1;
        if (s < -1) s = -1;
        out[i] = (int16_t)(s * 32767 * 0.5f);
    }
}

static void beep(float f, float t)
{
    if (!audioDev) return;
    SDL_LockAudioDevice(audioDev);
    aBeepFreq = f; aBeepTime = t;
    SDL_UnlockAudioDevice(audioDev);
}

static void crashSound(float amt)
{
    if (!audioDev) return;
    SDL_LockAudioDevice(audioDev);
    aCrash = amt;
    SDL_UnlockAudioDevice(audioDev);
}

/* ------------------------------------------------------------------ */
/* Corrida                                                             */
/* ------------------------------------------------------------------ */
static const char *driverNames[NUM_CARS] = {
    "VOCE", "RAPOSO", "BIANCA", "TORRES", "NAKAMURA", "OKAFOR", "LINDQVIST", "DUARTE"
};

static void startRace(void)
{
    static const float diffMul[3] = { 0.90f, 1.0f, 1.07f };
    buildTrack(curTrack);
    for (int i = 0; i < NUM_CARS; i++) {
        Car *c = &cars[i];
        int slot = (i == 0) ? NUM_CARS - 1 : i - 1;
        memset(c, 0, sizeof *c);
        c->dist = -(400.0 + slot * 700.0);
        c->offset = c->lane = (slot % 2 == 0) ? -0.45f : 0.45f;
        c->name = driverNames[i];
        c->maxSpd = (i == 0) ? MAX_SPEED
                             : MAX_SPEED * (0.80f + 0.12f * (float)(NUM_CARS - 2 - slot) / (NUM_CARS - 2)) * diffMul[difficulty];
    }
    playerX = PL.offset;
    gear = 0; nitros = 3; nitroT = 0; fuel = 100; shiftT = 0; rpmDisp = 0;
    raceTime = 0; lapStart = 0; bestLap = 0; lastLap = 0; playerLap = 1;
    countdown = 3.0f; lastCount = 4;
    state = ST_COUNTDOWN; paused = 0; msgT = 0;
    position = wrapL(PL.dist - playerZ);
}

static int cmpRank(const void *a, const void *b)
{
    const Car *x = &cars[*(const int *)a], *y = &cars[*(const int *)b];
    if (x->finished && y->finished) return x->finishTime < y->finishTime ? -1 : 1;
    if (x->finished) return -1;
    if (y->finished) return 1;
    return x->dist > y->dist ? -1 : (x->dist < y->dist ? 1 : 0);
}

static int computeOrder(void)
{
    for (int i = 0; i < NUM_CARS; i++) order[i] = i;
    qsort(order, NUM_CARS, sizeof(int), cmpRank);
    for (int i = 0; i < NUM_CARS; i++)
        if (order[i] == 0) return i + 1;
    return NUM_CARS;
}

static void updatePlayer(float dt, Input in)
{
    Segment *ps = findSeg(wrapL(PL.dist));
    float spct = PL.speed / MAX_SPEED;
    float dx = dt * 2.0f * fminf(spct, 1.0f);
    playerTurn = 0;
    if (in.left) { playerX -= dx; playerTurn = -1; }
    else if (in.right) { playerX += dx; playerTurn = 1; }
    playerX -= dx * spct * ps->curve * track->centrifugal;

    /* cambio */
    float boost = nitroT > 0 ? 1.3f : 1.0f;
    float rpm = PL.speed / (gearTop[gear] * MAX_SPEED * boost);
    if (shiftT > 0) shiftT -= dt;
    if (!manual) {
        if (rpm > 0.97f && gear < 5 && in.acc) { gear++; shiftT = 0.15f; }
        else if (gear > 0 && PL.speed < gearTop[gear - 1] * MAX_SPEED * boost * 0.75f) gear--;
    }
    float gearCap = gearTop[gear] * MAX_SPEED * boost;
    if (fuel <= 0 && gearCap > MAX_SPEED * 0.35f) gearCap = MAX_SPEED * 0.35f;
    rpm = PL.speed / (gearTop[gear] * MAX_SPEED * boost);

    if (in.brk) PL.speed -= BRAKE * dt;
    else if (in.acc && shiftT <= 0) {
        float torque = rpm < 0.35f ? 0.3f + rpm : (rpm < 1.0f ? 0.85f + 0.15f * rpm : 0.0f);
        float a = ACCEL * gearMul[gear] * torque * (nitroT > 0 ? 1.6f : 1.0f);
        if (fuel <= 0) a *= 0.4f;
        if (PL.speed < gearCap) { PL.speed += a * dt; if (PL.speed > gearCap) PL.speed = gearCap; }
        else PL.speed -= DECEL * 1.5f * dt;
    } else PL.speed -= DECEL * dt;

    int offroad = playerX < -1 || playerX > 1;
    if (offroad && PL.speed > OFFROAD_LIMIT) PL.speed -= OFFROAD_DECEL * dt;

    /* combustivel e pit */
    if (in.acc && fuel > 0 && state == ST_RACE) {
        fuel -= dt * FUEL_RATE * (0.4f + 0.6f * spct);
        if (fuel <= 0) { fuel = 0; setMsg("SEM COMBUSTIVEL!", 2.5f); }
    }
    pitting = 0;
    if (isPit(ps->index) && playerX > 0.5f && playerX < 1.05f && fuel < 100) {
        fuel += dt * (12 + 70 * (1 - spct));
        if (fuel > 100) fuel = 100;
        pitting = 1;
    }
    if (nitroT > 0) nitroT -= dt;
    if (shake > 0) shake -= dt;

    /* colisao com objetos da margem */
    if (offroad) {
        int ids[2] = { ps->sprite, ps->sprite2 };
        float offs[2] = { ps->spriteOff, ps->spriteOff2 };
        for (int k = 0; k < 2; k++) {
            if (ids[k] < 0 || !sprites[ids[k]].solid) continue;
            float full = sprites[ids[k]].worldW / ROAD_W;
            float center = offs[k] < 0 ? offs[k] - full / 2 : offs[k] + full / 2;
            if (fabsf(playerX - center) < CAR_HALF + full * 0.25f) {
                if (PL.speed > MAX_SPEED / 5) { crashSound(1.0f); shake = 0.4f; }
                PL.speed = MAX_SPEED / 6;
                PL.dist -= wrapL(PL.dist) - ps->p1.z;
                break;
            }
        }
    }

    /* colisao com outros carros */
    for (int i = 1; i < NUM_CARS; i++) {
        Car *c = &cars[i];
        double d = diffWrap(c->dist - PL.dist);
        if (PL.speed > c->speed && d > 0 && d < CAR_LEN && fabsf(c->offset - playerX) < CAR_HALF * 1.8f) {
            if (PL.speed - c->speed > MAX_SPEED * 0.1f) { crashSound(0.6f); shake = 0.3f; }
            PL.speed = c->speed * 0.8f;
            PL.dist = c->dist - CAR_LEN;
            break;
        }
    }

    if (playerX < -2.5f) playerX = -2.5f;
    if (playerX > 2.5f) playerX = 2.5f;
    if (PL.speed < 0) PL.speed = 0;
    if (PL.speed > MAX_SPEED * 1.3f) PL.speed = MAX_SPEED * 1.3f;
    PL.dist += PL.speed * dt;
    PL.offset = playerX;

    float r = PL.speed / (gearTop[gear] * MAX_SPEED * boost);
    rpmDisp = r > 1.05f ? 1.05f : r;
    if (audioDev) {
        aRpm = rpmDisp + (nitroT > 0 ? 0.15f : 0);
        aNoise = offroad ? 0.6f * spct : ((in.left || in.right) && fabsf(ps->curve) * spct > 3 ? 0.12f : 0);
    }
}

static void updateAI(float dt)
{
    for (int i = 1; i < NUM_CARS; i++) {
        Car *c = &cars[i];
        Segment *s = findSeg(wrapL(c->dist));
        float target = c->maxSpd * (1.0f - fminf(fabsf(s->curve), 6) / 6 * 0.12f);
        double gap = PL.dist - c->dist;
        if (gap > trackLen * 0.15) target *= 1.06f;
        else if (gap < -trackLen * 0.25) target *= 0.94f;
        if (c->finished) target *= 0.6f;

        int steerDir = 0;
        for (int j = 0; j < NUM_CARS; j++) {
            if (j == i) continue;
            Car *o = &cars[j];
            double d = diffWrap(o->dist - c->dist);
            if (d > 0 && d < 3000 && fabsf(o->offset - c->offset) < 0.32f && (o->speed < target || d < 800)) {
                steerDir = c->offset > o->offset ? 1 : -1;
                if (c->offset > 0.65f) steerDir = -1;
                else if (c->offset < -0.65f) steerDir = 1;
                if (d < 500 && o->speed < c->speed) target = fminf(target, o->speed * 0.97f);
                break;
            }
        }
        if (steerDir) c->offset += steerDir * dt * 0.9f;
        else c->offset += (c->lane - c->offset) * dt * 0.5f;
        if (c->offset < -0.85f) c->offset = -0.85f;
        if (c->offset > 0.85f) c->offset = 0.85f;
        c->steer = steerDir ? steerDir : (fabsf(s->curve) > 2 ? (s->curve > 0 ? 1 : -1) : 0);
        if (frand() < dt / 4) c->lane = (frand() * 2 - 1) * 0.6f;

        if (c->speed < target) c->speed = fminf(target, c->speed + ACCEL * 1.1f * dt);
        else c->speed = fmaxf(target, c->speed - DECEL * 2 * dt);
        c->dist += c->speed * dt;
        if (!c->finished && c->dist >= LAPS * trackLen) { c->finished = 1; c->finishTime = raceTime; }
    }
}

static void updateBg(Segment *s, float spct, float dt)
{
    float segsPerSec = spct * 60.0f;
    farOff += s->curve * segsPerSec * dt * 0.5f;
    nearOff += s->curve * segsPerSec * dt * 1.0f;
    skyOff += s->curve * segsPerSec * dt * 0.25f;
}

static void update(float dt, Input in)
{
    animT += dt;
    if (msgT > 0) msgT -= dt;

    if (state == ST_MENU) {
        position = wrapL(position + MAX_SPEED * 0.45f * dt);
        updateBg(findSeg(position + playerZ), 0.45f, dt);
        playerX = sinf(animT * 0.5f) * 0.3f;
        playerTurn = 0;
        if (audioDev) aVol = 0;
        return;
    }
    if (paused) { if (audioDev) aVol = 0; return; }
    if (audioDev) aVol = 0.3f;

    if (state == ST_COUNTDOWN) {
        countdown -= dt;
        int c = (int)ceilf(countdown);
        if (c != lastCount) {
            lastCount = c;
            if (c > 0) beep(440, 0.15f);
            else { beep(880, 0.45f); state = ST_RACE; setMsg("VAI!", 1.2f); }
        }
        rpmDisp += ((in.acc ? 0.9f : 0.1f) - rpmDisp) * dt * 4;
        if (audioDev) { aRpm = rpmDisp; aNoise = 0; }
    } else {
        raceTime += dt;
        if (state == ST_RACE) updatePlayer(dt, in);
        else {
            Input autoIn = { 0, 0, playerX > 0.2f, playerX < -0.2f };
            updatePlayer(dt, autoIn);
            if (resultsDelay > 0) resultsDelay -= dt;
        }
        updateAI(dt);

        if (state == ST_RACE) {
            int lap = PL.dist < 0 ? 1 : (int)(PL.dist / trackLen) + 1;
            if (lap > playerLap) {
                double lt = raceTime - lapStart;
                lapStart = raceTime;
                lastLap = lt;
                if (bestLap == 0 || lt < bestLap) bestLap = lt;
                playerLap = lap;
                if (lap > LAPS) {
                    PL.finished = 1;
                    PL.finishTime = raceTime;
                    finishPos = computeOrder();
                    state = ST_RESULTS;
                    resultsDelay = 2.5f;
                    setMsg("CHEGADA!", 2.5f);
                    beep(990, 0.6f);
                } else if (lap == LAPS) setMsg("ULTIMA VOLTA!", 2.0f);
                else {
                    char b[32];
                    snprintf(b, sizeof b, "VOLTA %d", lap);
                    setMsg(b, 1.5f);
                }
            }
        }
    }
    position = wrapL(PL.dist - playerZ);
    updateBg(findSeg(wrapL(PL.dist)), PL.speed / MAX_SPEED, dt);
}

/* ------------------------------------------------------------------ */
/* Renderizacao                                                        */
/* ------------------------------------------------------------------ */
static float tri(float x) { x = x - floorf(x); return x < 0.5f ? x * 2 : 2 - x * 2; }

static float farHeight(int bg, float u)
{
    switch (bg) {
    case 0: return 6 + 12 * fmaxf(0, sinf(u * 0.012f)) + 6 * fmaxf(0, sinf(u * 0.031f + 1));
    case 1: {
        float s = sinf(u * 0.011f) + 0.5f * sinf(u * 0.029f + 1);
        if (s > 0.6f) return 42;
        if (s > 0.35f) return 10 + (s - 0.35f) / 0.25f * 32;
        return 8 + 2 * sinf(u * 0.1f);
    }
    case 2: return 20 + 45 * tri(u * 0.006f) + 18 * tri(u * 0.017f + 0.3f);
    default: return 20 + (float)(hash32((uint32_t)(int)floorf(u / 14)) % 50);
    }
}

static float nearHeight(int bg, float u)
{
    switch (bg) {
    case 0: return 8 + 5 * sinf(u * 0.025f) + 3 * sinf(u * 0.061f + 2);
    case 1: return 6 + 5 * sinf(u * 0.02f) + 2 * sinf(u * 0.05f);
    case 2: return 12 + 6 * sinf(u * 0.03f) + (float)(hash32((uint32_t)(int)floorf(u / 3)) % 4);
    default: return 8 + (float)(hash32((uint32_t)(int)floorf(u / 22) + 999u) % 22);
    }
}

static void drawBackground(const TrackDef *t)
{
    int hor = H / 2 + 6;
    for (int y = 0; y < H; y++) {
        uint32_t c = y < hor ? lerpC(t->skyTop, t->skyBot, (float)y / hor) : t->groundFar;
        for (int x = 0; x < W; x++) fb[y * W + x] = c;
    }
    if (t->night) {
        for (int i = 0; i < 140; i++) {
            uint32_t h = hash32((uint32_t)i * 7919u + 13u);
            int x = (int)((h % (W * 2)) - (int)(skyOff * 0.5f)) % W;
            if (x < 0) x += W;
            int y = (int)((h >> 12) % (hor - 25));
            fb[y * W + x] = (h >> 24) & 1 ? WHITE : RGB(150, 150, 190);
        }
        fillCircle(320, 32, 13, RGB(240, 240, 210));
        fillCircle(315, 29, 3, RGB(215, 215, 185));
        fillCircle(325, 38, 2, RGB(215, 215, 185));
    } else {
        if (t->bg == 1) {
            fillCircle(270, 50, 26, lerpC(t->skyBot, RGB(255, 240, 180), 0.5f));
            fillCircle(270, 50, 20, RGB(255, 245, 200));
        }
        for (int k = 0; k < 6; k++) {
            float cx = fmodf(k * 83.0f - skyOff * 0.5f, W + 120.0f);
            if (cx < 0) cx += W + 120;
            cx -= 60;
            float cy = 18 + (k * 37) % 50;
            uint32_t cc = lerpC(t->skyBot, WHITE, 0.75f);
            for (int e = 0; e < 4; e++) {
                float ex = cx + e * 9 - 13, rr = (e == 1 || e == 2) ? 8.f : 5.f;
                for (int y = (int)(cy - rr); y <= (int)(cy + rr * 0.6f); y++)
                    for (int x = (int)(ex - rr * 1.4f); x <= (int)(ex + rr * 1.4f); x++) {
                        float ddx = (x - ex) / (rr * 1.4f), ddy = (y - cy) / rr;
                        if (x >= 0 && x < W && y >= 0 && y < hor && ddx * ddx + ddy * ddy <= 1) fb[y * W + x] = cc;
                    }
            }
        }
    }
    /* montanhas / predios distantes */
    for (int x = 0; x < W; x++) {
        float u = x + farOff;
        int h = (int)farHeight(t->bg, u);
        int wx = (((int)floorf(u)) % 14 + 14) % 14;
        uint32_t bid = (uint32_t)(int)floorf(u / 14);
        for (int y = hor - h; y < hor; y++) {
            if (y < 0) continue;
            uint32_t c = t->far;
            int fromTop = y - (hor - h);
            if (t->bg == 2 && h > 48 && fromTop < (h - 48) * 0.8f + 2) c = RGB(240, 244, 252);
            if (t->bg == 1 && fromTop < 2) c = shade(t->far, 1.25f);
            if (t->bg == 3) {
                int row = (hor - y) / 4;
                if (wx > 0 && wx < 13 && (wx % 4 == 1 || wx % 4 == 2) && ((hor - y) % 4 == 1 || (hor - y) % 4 == 2) &&
                    hash32(bid * 131u + (uint32_t)row * 7u + (uint32_t)(wx / 4)) % 3 == 0)
                    c = RGB(230, 200, 100);
            }
            fb[y * W + x] = c;
        }
        float un = x + nearOff;
        int hn = (int)nearHeight(t->bg, un);
        for (int y = hor - hn; y < hor; y++)
            if (y >= 0) fb[y * W + x] = t->near;
    }
}

static void project(Pt *p, double camX, double camY, double camZ)
{
    p->cx = (float)(p->x - camX);
    p->cy = (float)(p->y - camY);
    p->cz = (float)(p->z - camZ);
    p->scale = camDepth / p->cz;
    p->sx = W / 2 + p->scale * p->cx * W / 2;
    p->sy = H / 2 - p->scale * p->cy * H / 2;
    p->sw = p->scale * ROAD_W * W / 2;
}

static uint32_t fogc(uint32_t c, float f) { return lerpC(track->fog, c, f); }

static void renderSegment(Segment *s, float clip)
{
    const TrackDef *t = track;
    float x1 = s->p1.sx, y1 = s->p1.sy, w1 = s->p1.sw;
    float x2 = s->p2.sx, y2 = s->p2.sy, w2 = s->p2.sw;
    int light = (s->index / RUMBLE_LEN) % 2 == 0;
    float f = s->fog;

    fillTrap(0, W, y1, 0, W, y2, fogc(light ? t->grassL : t->grassD, f), clip);
    float r1 = w1 / 6, r2 = w2 / 6;
    uint32_t rc = fogc(light ? t->rumbleL : t->rumbleD, f);
    fillTrap(x1 - w1 - r1, x1 - w1, y1, x2 - w2 - r2, x2 - w2, y2, rc, clip);
    fillTrap(x1 + w1, x1 + w1 + r1, y1, x2 + w2, x2 + w2 + r2, y2, rc, clip);

    if (s->index < 2) { /* linha de chegada quadriculada */
        for (int k = 0; k < 12; k++) {
            float a = -1 + k / 6.0f, b = -1 + (k + 1) / 6.0f;
            uint32_t c = ((k + s->index) % 2) ? BLACK : WHITE;
            fillTrap(x1 + w1 * a, x1 + w1 * b, y1, x2 + w2 * a, x2 + w2 * b, y2, fogc(c, f), clip);
        }
        return;
    }
    fillTrap(x1 - w1, x1 + w1, y1, x2 - w2, x2 + w2, y2, fogc(light ? t->roadL : t->roadD, f), clip);

    if (isPit(s->index)) {
        uint32_t pc = lerpC(light ? t->roadL : t->roadD, RGB(230, 190, 40), 0.3f);
        fillTrap(x1 + w1 * 0.55f, x1 + w1, y1, x2 + w2 * 0.55f, x2 + w2, y2, fogc(pc, f), clip);
        if (light) {
            float l1 = w1 / 40, l2 = w2 / 40;
            fillTrap(x1 + w1 * 0.55f - l1, x1 + w1 * 0.55f + l1, y1, x2 + w2 * 0.55f - l2, x2 + w2 * 0.55f + l2, y2,
                     fogc(RGB(250, 220, 60), f), clip);
        }
    }
    if (light) {
        float l1 = w1 / 32, l2 = w2 / 32;
        float lw1 = w1 * 2 / LANES, lw2 = w2 * 2 / LANES;
        for (int lane = 1; lane < LANES; lane++) {
            float lx1 = x1 - w1 + lw1 * lane, lx2 = x2 - w2 + lw2 * lane;
            fillTrap(lx1 - l1 / 2, lx1 + l1 / 2, y1, lx2 - l2 / 2, lx2 + l2 / 2, y2, fogc(t->lane, f), clip);
        }
    }
}

static void drawSegSprite(Segment *s, int id, float off)
{
    if (id < 0) return;
    float x = s->p1.sx + s->p1.scale * off * ROAD_W * W / 2;
    drawSprite(&sprites[id], x, s->p1.sy, s->p1.scale, off < 0 ? -1.0f : 0.0f, -1.0f, s->clip, s->fog, track->fog);
}

static void renderWorld(int withCars)
{
    Segment *base = findSeg(position);
    float basePct = (float)(fmod(position, SEG_LEN) / SEG_LEN);
    Segment *ps = findSeg(position + playerZ);
    float pPct = (float)(fmod(position + playerZ, SEG_LEN) / SEG_LEN);
    float playerY = ps->p1.y + (ps->p2.y - ps->p1.y) * pPct;
    float camX = playerX * ROAD_W;
    if (shake > 0) camX += (frand() - 0.5f) * 120 * shake;

    drawBackground(track);

    float maxy = H, x = 0, dx = -(base->curve * basePct);
    for (int n = 0; n < DRAW_DIST; n++) {
        Segment *s = &segs[(base->index + n) % segCount];
        s->looped = s->index < base->index;
        float d = (float)n / DRAW_DIST;
        s->fog = 1.0f / expf(d * d * track->fogDensity);
        s->clip = maxy;
        double camZ = position - (s->looped ? trackLen : 0);
        project(&s->p1, camX - x, playerY + CAM_HEIGHT, camZ);
        project(&s->p2, camX - x - dx, playerY + CAM_HEIGHT, camZ);
        x += dx;
        dx += s->curve;
        s->visible = s->p1.cz > camDepth;
        if (s->p1.cz <= camDepth || s->p2.sy >= s->p1.sy || s->p2.sy >= maxy) continue;
        renderSegment(s, maxy);
        maxy = s->p2.sy;
    }

    int carSeg[NUM_CARS];
    for (int i = 0; i < NUM_CARS; i++) {
        double rel = wrapL(wrapL(cars[i].dist) - position);
        carSeg[i] = (withCars && i > 0 && rel > 300 && rel < DRAW_DIST * SEG_LEN) ? findSeg(wrapL(cars[i].dist))->index : -1;
    }

    for (int n = DRAW_DIST - 1; n >= 1; n--) {
        Segment *s = &segs[(base->index + n) % segCount];
        if (!s->visible) continue;
        drawSegSprite(s, s->sprite, s->spriteOff);
        drawSegSprite(s, s->sprite2, s->spriteOff2);
        for (int i = 1; i < NUM_CARS; i++) {
            if (carSeg[i] != s->index) continue;
            Car *c = &cars[i];
            float pct = (float)((wrapL(c->dist) - s->index * SEG_LEN) / SEG_LEN);
            float sc = s->p1.scale + (s->p2.scale - s->p1.scale) * pct;
            float cx = s->p1.sx + (s->p2.sx - s->p1.sx) * pct + sc * c->offset * ROAD_W * W / 2;
            float cy = s->p1.sy + (s->p2.sy - s->p1.sy) * pct;
            drawSprite(&carSpr[i][c->steer + 1], cx, cy, sc, -0.5f, -1.0f, s->clip, s->fog, track->fog);
        }
    }

    /* carro do jogador */
    float spct = PL.speed / MAX_SPEED;
    int offroad = playerX < -1 || playerX > 1;
    float bounce = (state == ST_MENU) ? 0 : (float)((rand() % 3) - 1) * spct * (offroad ? 2.0f : 0.7f);
    float sc = camDepth / (float)playerZ;
    float dw = CAR_W * sc * W / 2, dh = dw * 28 / 48;
    float px = W / 2.0f, py = H - 4 + bounce;
    drawSprite(&carSpr[0][playerTurn + 1], px, py, sc, -0.5f, -1.0f, H, 1, 0);
    if (nitroT > 0 && state != ST_MENU) {
        for (int e = 0; e < 2; e++) {
            float ex = px - dw / 2 + dw * (e ? 32.5f : 15.5f) / 48;
            int fl = 4 + rand() % 7;
            fillRect((int)ex - 3, (int)(py - dh * 0.05f), 6, fl, RGB(255, 140, 20));
            fillRect((int)ex - 1, (int)(py - dh * 0.05f), 3, fl - 2, RGB(255, 240, 120));
        }
    }
}

static void fmtTime(double t, char *out, size_t n)
{
    int m = (int)(t / 60);
    snprintf(out, n, "%d:%05.2f", m, t - m * 60);
}

static void drawHUD(void)
{
    char buf[64], tb[32];
    int lap = playerLap > LAPS ? LAPS : playerLap;

    darkenRect(2, 2, 118, 36, 0.5f);
    snprintf(buf, sizeof buf, "VOLTA %d/%d", lap, LAPS);
    drawTextS(6, 6, buf, WHITE, 1);
    fmtTime(raceTime, tb, sizeof tb);
    snprintf(buf, sizeof buf, "TEMPO  %s", tb);
    drawTextS(6, 16, buf, WHITE, 1);
    if (bestLap > 0) { fmtTime(bestLap, tb, sizeof tb); snprintf(buf, sizeof buf, "MELHOR %s", tb); }
    else snprintf(buf, sizeof buf, "MELHOR -:--.--");
    drawTextS(6, 26, buf, RGB(180, 220, 255), 1);

    int pos = computeOrder();
    darkenRect(W - 70, 2, 68, 36, 0.5f);
    drawTextS(W - 66, 5, "POSICAO", WHITE, 1);
    snprintf(buf, sizeof buf, "%d", pos);
    drawTextS(W - 60, 15, buf, pos <= 3 ? YELLOW : WHITE, 3);
    snprintf(buf, sizeof buf, "/%d", NUM_CARS);
    drawTextS(W - 38, 29, buf, WHITE, 1);

    /* barra de progresso da volta */
    int bx = 135, bw = 130;
    fillRect(bx, 9, bw, 2, RGB(30, 30, 30));
    fillRect(bx, 7, 1, 6, WHITE);
    fillRect(bx + bw - 1, 7, 1, 6, WHITE);
    static const uint32_t dotC[NUM_CARS] = {
        RGB(255, 40, 40), RGB(60, 110, 240), RGB(250, 210, 40), RGB(40, 190, 80),
        RGB(235, 235, 235), RGB(170, 80, 220), RGB(250, 140, 40), RGB(50, 210, 220)
    };
    for (int i = NUM_CARS - 1; i >= 0; i--) {
        int dx = bx + (int)(wrapL(cars[i].dist) / trackLen * bw);
        if (i == 0) { fillRect(dx - 2, 5, 5, 9, BLACK); fillRect(dx - 1, 6, 3, 7, dotC[0]); }
        else fillRect(dx - 1, 8, 3, 4, dotC[i]);
    }

    /* velocimetro, marcha, rpm */
    darkenRect(2, H - 46, 108, 44, 0.5f);
    snprintf(buf, sizeof buf, "%3d", (int)(PL.speed / MAX_SPEED * KMH_FACTOR));
    drawTextS(6, H - 42, buf, WHITE, 3);
    drawTextS(64, H - 28, "KM/H", WHITE, 1);
    snprintf(buf, sizeof buf, "%c%d", manual ? 'M' : 'A', gear + 1);
    drawTextS(70, H - 42, buf, YELLOW, 2);
    int lit = (int)(rpmDisp * 20);
    for (int i = 0; i < 20; i++) {
        uint32_t c = i < 13 ? RGB(40, 220, 60) : (i < 17 ? RGB(250, 210, 30) : RGB(240, 40, 30));
        fillRect(6 + i * 5, H - 12, 4, 7, i < lit ? c : RGB(40, 40, 40));
    }

    /* combustivel e nitro */
    darkenRect(W - 110, H - 46, 108, 44, 0.5f);
    drawTextS(W - 106, H - 42, "COMB", WHITE, 1);
    fillRect(W - 76, H - 42, 66, 7, RGB(40, 40, 40));
    uint32_t fc = fuel > 25 ? RGB(40, 200, 60) : RGB(240, 50, 30);
    if (fuel > 25 || fmodf(animT, 0.5f) < 0.3f) fillRect(W - 75, H - 41, (int)(64 * fuel / 100), 5, fc);
    drawTextS(W - 106, H - 28, "NITRO", WHITE, 1);
    for (int i = 0; i < 3; i++) {
        fillRect(W - 70 + i * 20, H - 30, 16, 10, RGB(20, 20, 20));
        if (i < nitros) fillRect(W - 69 + i * 20, H - 29, 14, 8, RGB(40, 160, 255));
    }
    if (nitroT > 0) fillRect(W - 106, H - 14, (int)(96 * nitroT / 2.5f), 4, RGB(255, 150, 30));

    if (pitting) drawTextC(H - 66, "ABASTECENDO...", RGB(120, 255, 120), 1);
    else if (fuel > 0 && fuel < 25 && fmodf(animT, 1.0f) < 0.6f)
        drawTextC(H - 66, "COMBUSTIVEL BAIXO - PIT NA RETA FINAL", RGB(255, 120, 80), 1);

    if (msgT > 0) drawTextC(70, msg, YELLOW, 3);
    if (state == ST_RACE && lastLap > 0 && msgT > 0 && strncmp(msg, "VOLTA", 5) == 0) {
        fmtTime(lastLap, tb, sizeof tb);
        snprintf(buf, sizeof buf, "VOLTA ANTERIOR %s", tb);
        drawTextC(98, buf, WHITE, 1);
    }
}

static const char *diffNames[3] = { "FACIL", "NORMAL", "DIFICIL" };

static void drawMenu(void)
{
    darkenRect(0, 0, W, H, 0.6f);
    drawTextS((W - textW("TURBO ASFALTO", 4)) / 2 + 2, 22, "TURBO ASFALTO", RGB(200, 30, 30), 4);
    drawTextS((W - textW("TURBO ASFALTO", 4)) / 2, 20, "TURBO ASFALTO", YELLOW, 4);
    drawTextC(54, "CORRIDA ARCADE PSEUDO-3D", WHITE, 1);

    darkenRect(70, 76, 260, 92, 0.5f);
    char buf[4][64];
    snprintf(buf[0], 64, "PISTA: < %s >", tracks[curTrack].name);
    snprintf(buf[1], 64, "CAMBIO: < %s >", manual ? "MANUAL" : "AUTOMATICO");
    snprintf(buf[2], 64, "DIFICULDADE: < %s >", diffNames[difficulty]);
    snprintf(buf[3], 64, "INICIAR CORRIDA");
    for (int i = 0; i < 4; i++) {
        int y = 86 + i * 20;
        uint32_t c = (i == menuSel) ? YELLOW : WHITE;
        drawTextC(y, buf[i], c, 1);
        if (i == menuSel && fmodf(animT, 0.6f) < 0.4f) {
            int tw = textW(buf[i], 1);
            drawTextS((W - tw) / 2 - 14, y, ">", YELLOW, 1);
            drawTextS((W + tw) / 2 + 8, y, "<", YELLOW, 1);
        }
    }
    drawTextC(184, "SETAS: DIRIGIR   ESPACO: NITRO", RGB(200, 200, 200), 1);
    drawTextC(196, "A/Z: MARCHAS (MANUAL)   P: PAUSA", RGB(200, 200, 200), 1);
    drawTextC(208, "PIT: FAIXA AMARELA A DIREITA NA RETA FINAL", RGB(200, 200, 200), 1);
    drawTextC(224, "ENTER: CORRER   ESC: SAIR", YELLOW, 1);
}

static void drawResults(void)
{
    char buf[80], tb[32];
    darkenRect(40, 20, W - 80, H - 40, 0.35f);
    drawTextC(28, "RESULTADO", YELLOW, 3);
    snprintf(buf, sizeof buf, "VOCE TERMINOU EM %d LUGAR", finishPos);
    drawTextC(54, buf, finishPos == 1 ? YELLOW : WHITE, 1);
    computeOrder();
    for (int k = 0; k < NUM_CARS; k++) {
        Car *c = &cars[order[k]];
        if (c->finished) fmtTime(c->finishTime, tb, sizeof tb);
        else snprintf(tb, sizeof tb, "CORRENDO");
        snprintf(buf, sizeof buf, "%d. %-10s %s", k + 1, c->name, tb);
        drawTextS(110, 72 + k * 13, buf, order[k] == 0 ? YELLOW : WHITE, 1);
    }
    if (bestLap > 0) {
        fmtTime(bestLap, tb, sizeof tb);
        snprintf(buf, sizeof buf, "MELHOR VOLTA %s", tb);
        drawTextC(182, buf, RGB(180, 220, 255), 1);
    }
    if (fmodf(animT, 1.0f) < 0.7f) drawTextC(200, "ENTER: MENU", YELLOW, 1);
}

static void render(void)
{
    renderWorld(state != ST_MENU);
    if (state == ST_MENU) { drawMenu(); return; }
    drawHUD();
    if (state == ST_COUNTDOWN) {
        char b[8];
        snprintf(b, sizeof b, "%d", (int)ceilf(countdown));
        drawTextC(70, b, YELLOW, 6);
    }
    if (state == ST_RESULTS && resultsDelay <= 0) drawResults();
    if (paused) {
        darkenRect(0, 0, W, H, 0.5f);
        drawTextC(100, "PAUSA", WHITE, 4);
        drawTextC(140, "P: CONTINUAR   ESC: MENU", WHITE, 1);
    }
}

/* ------------------------------------------------------------------ */
/* Entrada                                                             */
/* ------------------------------------------------------------------ */
static SDL_GameController *pad = NULL;

static void goMenu(void)
{
    state = ST_MENU;
    paused = 0;
    buildTrack(curTrack);
    position = 0;
    playerX = 0;
    PL.speed = 0;
    nitroT = 0;
}

static void menuChange(int dir)
{
    if (menuSel == 0) { curTrack = (curTrack + dir + 4) % 4; buildTrack(curTrack); position = 0; }
    else if (menuSel == 1) manual = !manual;
    else if (menuSel == 2) difficulty = (difficulty + dir + 3) % 3;
    beep(660, 0.05f);
}

typedef enum { A_NONE, A_UP, A_DOWN, A_LEFT, A_RIGHT, A_OK, A_BACK, A_NITRO, A_SHIFTUP, A_SHIFTDN, A_PAUSE } Action;

/* retorna 0 para sair do jogo */
static int handleAction(Action a)
{
    if (state == ST_MENU) {
        switch (a) {
        case A_UP: menuSel = (menuSel + 3) % 4; beep(520, 0.04f); break;
        case A_DOWN: menuSel = (menuSel + 1) % 4; beep(520, 0.04f); break;
        case A_LEFT: menuChange(-1); break;
        case A_RIGHT: menuChange(1); break;
        case A_OK:
            if (menuSel == 3 || menuSel == 0) startRace();
            else menuChange(1);
            break;
        case A_BACK: return 0;
        default: break;
        }
        return 1;
    }
    switch (a) {
    case A_BACK: goMenu(); break;
    case A_PAUSE: if (state != ST_RESULTS) paused = !paused; break;
    case A_OK:
        if (state == ST_RESULTS && resultsDelay <= 0) goMenu();
        else if (paused) paused = 0;
        break;
    case A_NITRO:
        if (state == ST_RACE && !paused && nitros > 0 && nitroT <= 0) {
            nitros--; nitroT = 2.5f;
            setMsg("NITRO!", 1.0f);
            crashSound(0.35f);
        }
        break;
    case A_SHIFTUP: if (manual && gear < 5 && state == ST_RACE) { gear++; shiftT = 0.12f; } break;
    case A_SHIFTDN: if (manual && gear > 0 && state == ST_RACE) { gear--; shiftT = 0.12f; } break;
    default: break;
    }
    return 1;
}

static Action keyAction(SDL_Keycode k)
{
    switch (k) {
    case SDLK_UP: return A_UP;
    case SDLK_DOWN: return A_DOWN;
    case SDLK_LEFT: return A_LEFT;
    case SDLK_RIGHT: return A_RIGHT;
    case SDLK_RETURN: case SDLK_KP_ENTER: return A_OK;
    case SDLK_ESCAPE: return A_BACK;
    case SDLK_SPACE: return A_NITRO;
    case SDLK_a: return A_SHIFTUP;
    case SDLK_z: return A_SHIFTDN;
    case SDLK_p: return A_PAUSE;
    default: return A_NONE;
    }
}

static Action padAction(int b)
{
    switch (b) {
    case SDL_CONTROLLER_BUTTON_DPAD_UP: return A_UP;
    case SDL_CONTROLLER_BUTTON_DPAD_DOWN: return A_DOWN;
    case SDL_CONTROLLER_BUTTON_DPAD_LEFT: return state == ST_MENU ? A_LEFT : A_NONE;
    case SDL_CONTROLLER_BUTTON_DPAD_RIGHT: return state == ST_MENU ? A_RIGHT : A_NONE;
    case SDL_CONTROLLER_BUTTON_A: return state == ST_RACE ? A_NONE : A_OK;
    case SDL_CONTROLLER_BUTTON_Y: case SDL_CONTROLLER_BUTTON_X: return A_NITRO;
    case SDL_CONTROLLER_BUTTON_RIGHTSHOULDER: return A_SHIFTUP;
    case SDL_CONTROLLER_BUTTON_LEFTSHOULDER: return A_SHIFTDN;
    case SDL_CONTROLLER_BUTTON_START: return state == ST_MENU ? A_OK : A_PAUSE;
    case SDL_CONTROLLER_BUTTON_BACK: return A_BACK;
    default: return A_NONE;
    }
}

static Input readInput(void)
{
    const Uint8 *k = SDL_GetKeyboardState(NULL);
    Input in = { k[SDL_SCANCODE_UP], k[SDL_SCANCODE_DOWN], k[SDL_SCANCODE_LEFT], k[SDL_SCANCODE_RIGHT] };
    if (pad) {
        int ax = SDL_GameControllerGetAxis(pad, SDL_CONTROLLER_AXIS_LEFTX);
        in.acc |= SDL_GameControllerGetButton(pad, SDL_CONTROLLER_BUTTON_A) ||
                  SDL_GameControllerGetAxis(pad, SDL_CONTROLLER_AXIS_TRIGGERRIGHT) > 8000;
        in.brk |= SDL_GameControllerGetButton(pad, SDL_CONTROLLER_BUTTON_B) ||
                  SDL_GameControllerGetAxis(pad, SDL_CONTROLLER_AXIS_TRIGGERLEFT) > 8000;
        in.left |= ax < -12000 || SDL_GameControllerGetButton(pad, SDL_CONTROLLER_BUTTON_DPAD_LEFT);
        in.right |= ax > 12000 || SDL_GameControllerGetButton(pad, SDL_CONTROLLER_BUTTON_DPAD_RIGHT);
    }
    return in;
}

/* ------------------------------------------------------------------ */
/* main                                                                */
/* ------------------------------------------------------------------ */
int main(int argc, char **argv)
{
    (void)argc; (void)argv;
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_GAMECONTROLLER) != 0) {
        fprintf(stderr, "SDL_Init falhou: %s\n", SDL_GetError());
        return 1;
    }
    SDL_Window *win = SDL_CreateWindow("Turbo Asfalto", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                                       W * WIN_SCALE, H * WIN_SCALE, SDL_WINDOW_RESIZABLE);
    if (!win) { fprintf(stderr, "Janela: %s\n", SDL_GetError()); return 1; }
    SDL_Renderer *ren = SDL_CreateRenderer(win, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
    if (!ren) ren = SDL_CreateRenderer(win, -1, 0);
    if (!ren) { fprintf(stderr, "Renderer: %s\n", SDL_GetError()); return 1; }
    SDL_RenderSetLogicalSize(ren, W, H);
    SDL_Texture *tex = SDL_CreateTexture(ren, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, W, H);

    SDL_AudioSpec want, have;
    SDL_zero(want);
    want.freq = 44100;
    want.format = AUDIO_S16SYS;
    want.channels = 1;
    want.samples = 1024;
    want.callback = audioCB;
    audioDev = SDL_OpenAudioDevice(NULL, 0, &want, &have, 0);
    if (audioDev) SDL_PauseAudioDevice(audioDev, 0);
    else fprintf(stderr, "Aviso: sem audio (%s)\n", SDL_GetError());

    for (int i = 0; i < SDL_NumJoysticks() && !pad; i++)
        if (SDL_IsGameController(i)) pad = SDL_GameControllerOpen(i);

    camDepth = 1.0f / tanf((FOV / 2) * (float)M_PI / 180.0f);
    playerZ = CAM_HEIGHT * camDepth;
    srand(1234);
    makeSprites();
    goMenu();

    Uint64 freq = SDL_GetPerformanceFrequency(), prev = SDL_GetPerformanceCounter();
    double acc = 0;
    int running = 1;
    while (running) {
        SDL_Event e;
        while (SDL_PollEvent(&e)) {
            if (e.type == SDL_QUIT) running = 0;
            else if (e.type == SDL_KEYDOWN && !e.key.repeat) {
                if (!handleAction(keyAction(e.key.keysym.sym))) running = 0;
            } else if (e.type == SDL_CONTROLLERDEVICEADDED && !pad) {
                pad = SDL_GameControllerOpen(e.cdevice.which);
            } else if (e.type == SDL_CONTROLLERBUTTONDOWN) {
                if (!handleAction(padAction(e.cbutton.button))) running = 0;
            }
        }
        Uint64 now = SDL_GetPerformanceCounter();
        acc += (double)(now - prev) / freq;
        prev = now;
        if (acc > 0.25) acc = 0.25;
        Input in = readInput();
        while (acc >= STEP) { update((float)STEP, in); acc -= STEP; }

        render();
        SDL_UpdateTexture(tex, NULL, fb, W * sizeof(uint32_t));
        SDL_RenderClear(ren);
        SDL_RenderCopy(ren, tex, NULL, NULL);
        SDL_RenderPresent(ren);
    }

    if (audioDev) SDL_CloseAudioDevice(audioDev);
    if (pad) SDL_GameControllerClose(pad);
    SDL_DestroyTexture(tex);
    SDL_DestroyRenderer(ren);
    SDL_DestroyWindow(win);
    SDL_Quit();
    return 0;
}
