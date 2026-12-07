/* Software rendering into the RAM frame (fb), copied to HDMI by hw_present. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "game.h"

unsigned long g_tick;

const Outfit OUTFIT_PLAYER = {
    RGB(0, 2, 3), RGB(7, 1, 0), RGB(4, 0, 0), RGB(2, 1, 0), C_SKIN, C_WHITE
};

/* ---------------------------------------------------------------- random */
static uint32_t rng_state = 0x1234567u;
uint32_t rng(void)
{
    rng_state ^= rng_state << 13;
    rng_state ^= rng_state >> 17;
    rng_state ^= rng_state << 5;
    return rng_state;
}
void rng_seed(uint32_t s) { rng_state = s ? s : 1; }
int rnd(int lo, int hi) { return lo + (int)(rng() % (uint32_t)(hi - lo + 1)); }

/* ------------------------------------------------------------ primitives */
void clear(uint8_t c) { memset(fb, c, sizeof(fb)); }

void pset(int x, int y, uint8_t c)
{
    if ((unsigned)x < SCR_W && (unsigned)y < SCR_H)
        fb[y][x] = c;
}

void rect(int x, int y, int w, int h, uint8_t c)
{
    int x1 = x + w, y1 = y + h;
    if (x < 0) x = 0;
    if (y < 0) y = 0;
    if (x1 > SCR_W) x1 = SCR_W;
    if (y1 > SCR_H) y1 = SCR_H;
    if (x >= x1 || y >= y1) return;
    for (; y < y1; y++)
        memset(&fb[y][x], c, x1 - x);
}

void frame_rect(int x, int y, int w, int h, uint8_t c)
{
    rect(x, y, w, 1, c);
    rect(x, y + h - 1, w, 1, c);
    rect(x, y, 1, h, c);
    rect(x + w - 1, y, 1, h, c);
}

void line(int x0, int y0, int x1, int y1, uint8_t c)
{
    int dx = abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
    int dy = -abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
    int err = dx + dy, e2;
    for (;;) {
        pset(x0, y0, c);
        if (x0 == x1 && y0 == y1) break;
        e2 = 2 * err;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

void circle_fill(int cx, int cy, int r, uint8_t c)
{
    int y, x;
    for (y = -r; y <= r; y++) {
        for (x = 0; x * x + y * y <= r * r + r; x++) { }
        rect(cx - x + 1, cy + y, 2 * x - 1, 1, c);
    }
}

void circle(int cx, int cy, int r, uint8_t c)
{
    int x = r, y = 0, err = 1 - r;
    while (x >= y) {
        pset(cx + x, cy + y, c); pset(cx - x, cy + y, c);
        pset(cx + x, cy - y, c); pset(cx - x, cy - y, c);
        pset(cx + y, cy + x, c); pset(cx - y, cy + x, c);
        pset(cx + y, cy - x, c); pset(cx - y, cy - x, c);
        y++;
        if (err < 0) err += 2 * y + 1;
        else { x--; err += 2 * (y - x) + 1; }
    }
}

void ellipse_fill(int cx, int cy, int rx, int ry, uint8_t c)
{
    int y, x;
    if (rx <= 0 || ry <= 0) return;
    for (y = -ry; y <= ry; y++) {
        for (x = 0; (x * x * ry * ry + y * y * rx * rx) <= rx * rx * ry * ry; x++) { }
        if (x > 0) rect(cx - x + 1, cy + y, 2 * x - 1, 1, c);
    }
}

void darken(int x, int y, int w, int h)
{
    int i, j;
    for (j = y; j < y + h; j++) {
        if ((unsigned)j >= SCR_H) continue;
        for (i = x; i < x + w; i++) {
            uint8_t c;
            if ((unsigned)i >= SCR_W) continue;
            c = fb[j][i];
            fb[j][i] = (uint8_t)((((c >> 5) >> 1) << 5) | ((((c >> 2) & 7) >> 1) << 2) | ((c & 3) >> 1));
        }
    }
}

/* ------------------------------------------------------------------ font */
static const uint8_t font[64][7] = {
    [' ' - 32] = {0, 0, 0, 0, 0, 0, 0},
    ['!' - 32] = {0x04, 0x04, 0x04, 0x04, 0x04, 0x00, 0x04},
    ['"' - 32] = {0x0A, 0x0A, 0x00, 0x00, 0x00, 0x00, 0x00},
    ['#' - 32] = {0x0A, 0x0A, 0x1F, 0x0A, 0x1F, 0x0A, 0x0A},
    ['%' - 32] = {0x18, 0x19, 0x02, 0x04, 0x08, 0x13, 0x03},
    ['\'' - 32] = {0x0C, 0x04, 0x08, 0x00, 0x00, 0x00, 0x00},
    ['(' - 32] = {0x02, 0x04, 0x08, 0x08, 0x08, 0x04, 0x02},
    [')' - 32] = {0x08, 0x04, 0x02, 0x02, 0x02, 0x04, 0x08},
    ['*' - 32] = {0x00, 0x04, 0x15, 0x0E, 0x15, 0x04, 0x00},
    ['+' - 32] = {0x00, 0x04, 0x04, 0x1F, 0x04, 0x04, 0x00},
    [',' - 32] = {0x00, 0x00, 0x00, 0x00, 0x0C, 0x04, 0x08},
    ['-' - 32] = {0x00, 0x00, 0x00, 0x1F, 0x00, 0x00, 0x00},
    ['.' - 32] = {0x00, 0x00, 0x00, 0x00, 0x00, 0x0C, 0x0C},
    ['/' - 32] = {0x00, 0x01, 0x02, 0x04, 0x08, 0x10, 0x00},
    ['0' - 32] = {0x0E, 0x11, 0x13, 0x15, 0x19, 0x11, 0x0E},
    ['1' - 32] = {0x04, 0x0C, 0x04, 0x04, 0x04, 0x04, 0x0E},
    ['2' - 32] = {0x0E, 0x11, 0x01, 0x02, 0x04, 0x08, 0x1F},
    ['3' - 32] = {0x1F, 0x02, 0x04, 0x02, 0x01, 0x11, 0x0E},
    ['4' - 32] = {0x02, 0x06, 0x0A, 0x12, 0x1F, 0x02, 0x02},
    ['5' - 32] = {0x1F, 0x10, 0x1E, 0x01, 0x01, 0x11, 0x0E},
    ['6' - 32] = {0x06, 0x08, 0x10, 0x1E, 0x11, 0x11, 0x0E},
    ['7' - 32] = {0x1F, 0x01, 0x02, 0x04, 0x08, 0x08, 0x08},
    ['8' - 32] = {0x0E, 0x11, 0x11, 0x0E, 0x11, 0x11, 0x0E},
    ['9' - 32] = {0x0E, 0x11, 0x11, 0x0F, 0x01, 0x02, 0x0C},
    [':' - 32] = {0x00, 0x0C, 0x0C, 0x00, 0x0C, 0x0C, 0x00},
    ['<' - 32] = {0x02, 0x04, 0x08, 0x10, 0x08, 0x04, 0x02},
    ['=' - 32] = {0x00, 0x00, 0x1F, 0x00, 0x1F, 0x00, 0x00},
    ['>' - 32] = {0x08, 0x04, 0x02, 0x01, 0x02, 0x04, 0x08},
    ['?' - 32] = {0x0E, 0x11, 0x01, 0x02, 0x04, 0x00, 0x04},
    ['A' - 32] = {0x0E, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11},
    ['B' - 32] = {0x1E, 0x11, 0x11, 0x1E, 0x11, 0x11, 0x1E},
    ['C' - 32] = {0x0E, 0x11, 0x10, 0x10, 0x10, 0x11, 0x0E},
    ['D' - 32] = {0x1C, 0x12, 0x11, 0x11, 0x11, 0x12, 0x1C},
    ['E' - 32] = {0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x1F},
    ['F' - 32] = {0x1F, 0x10, 0x10, 0x1E, 0x10, 0x10, 0x10},
    ['G' - 32] = {0x0E, 0x11, 0x10, 0x17, 0x11, 0x11, 0x0F},
    ['H' - 32] = {0x11, 0x11, 0x11, 0x1F, 0x11, 0x11, 0x11},
    ['I' - 32] = {0x0E, 0x04, 0x04, 0x04, 0x04, 0x04, 0x0E},
    ['J' - 32] = {0x07, 0x02, 0x02, 0x02, 0x02, 0x12, 0x0C},
    ['K' - 32] = {0x11, 0x12, 0x14, 0x18, 0x14, 0x12, 0x11},
    ['L' - 32] = {0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x1F},
    ['M' - 32] = {0x11, 0x1B, 0x15, 0x15, 0x11, 0x11, 0x11},
    ['N' - 32] = {0x11, 0x11, 0x19, 0x15, 0x13, 0x11, 0x11},
    ['O' - 32] = {0x0E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E},
    ['P' - 32] = {0x1E, 0x11, 0x11, 0x1E, 0x10, 0x10, 0x10},
    ['Q' - 32] = {0x0E, 0x11, 0x11, 0x11, 0x15, 0x12, 0x0D},
    ['R' - 32] = {0x1E, 0x11, 0x11, 0x1E, 0x14, 0x12, 0x11},
    ['S' - 32] = {0x0F, 0x10, 0x10, 0x0E, 0x01, 0x01, 0x1E},
    ['T' - 32] = {0x1F, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04},
    ['U' - 32] = {0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E},
    ['V' - 32] = {0x11, 0x11, 0x11, 0x11, 0x11, 0x0A, 0x04},
    ['W' - 32] = {0x11, 0x11, 0x11, 0x15, 0x15, 0x15, 0x0A},
    ['X' - 32] = {0x11, 0x11, 0x0A, 0x04, 0x0A, 0x11, 0x11},
    ['Y' - 32] = {0x11, 0x11, 0x0A, 0x04, 0x04, 0x04, 0x04},
    ['Z' - 32] = {0x1F, 0x01, 0x02, 0x04, 0x08, 0x10, 0x1F},
};

int text_width(const char *s, int scale)
{
    int w = 0, best = 0;
    for (; *s; s++) {
        if (*s == '\n') { if (w > best) best = w; w = 0; continue; }
        w += 6 * scale;
    }
    if (w > best) best = w;
    return best ? best - scale : 0;
}

void text(int x, int y, const char *s, uint8_t c, int scale)
{
    int x0 = x, row, col;
    for (; *s; s++) {
        int ch = (unsigned char)*s;
        if (ch == '\n') { x = x0; y += 9 * scale; continue; }
        if (ch >= 'a' && ch <= 'z') ch -= 32;
        if (ch < 32 || ch > 95) ch = '?';
        for (row = 0; row < 7; row++) {
            uint8_t bits = font[ch - 32][row];
            for (col = 0; col < 5; col++)
                if (bits & (0x10 >> col))
                    rect(x + col * scale, y + row * scale, scale, scale, c);
        }
        x += 6 * scale;
    }
}

void text_shadow(int x, int y, const char *s, uint8_t c, int scale)
{
    text(x + scale, y + scale, s, C_BLACK, scale);
    text(x, y, s, c, scale);
}

void text_center(int y, const char *s, uint8_t c, int scale)
{
    text_shadow((SCR_W - text_width(s, scale)) / 2, y, s, c, scale);
}

void panel(int x, int y, int w, int h)
{
    rect(x, y, w, h, RGB(0, 0, 1));
    frame_rect(x, y, w, h, C_WHITE);
    frame_rect(x + 2, y + 2, w - 4, h - 4, RGB(2, 4, 3));
}

/* ---------------------------------------------------------------- sprites */
static int art_color(char ch, const Outfit *o)
{
    switch (ch) {
    case 'k': return C_BLACK;
    case 'w': return C_WHITE;
    case 's': return o->skin;
    case 'h': return o->hair;
    case 'r': return o->cap;
    case 'R': return o->brim;
    case 'c': return o->shirt;
    case 'p': return o->shorts;
    case 'y': return C_YELLOW;
    case 'g': return C_GOLD;
    case 'o': return C_ORANGE;
    case 'G': return C_GREY;
    case 'd': return C_DGREY;
    default:  return -1;
    }
}

void art(int x, int y, const char *const *rows, int w, int h,
         int flip, int scale, const Outfit *o)
{
    int r, c;
    for (r = 0; r < h; r++)
        for (c = 0; c < w; c++) {
            int col = art_color(rows[r][flip ? w - 1 - c : c], o);
            if (col >= 0)
                rect(x + c * scale, y + r * scale, scale, scale, (uint8_t)col);
        }
}

/* 12x16 person: head and body, legs are drawn separately per frame. */
static const char *const P_DOWN[13] = {
    "...kkkkkk...",
    "..krrrrrrk..",
    ".krrrwwrrrk.",
    ".kRRRRRRRRk.",
    ".khsssssshk.",
    ".kssksskssk.",
    "..kssssssk..",
    "...kssssk...",
    ".kcccccccck.",
    "ksccccccccsk",
    "ksccccccccsk",
    ".kppppppppk.",
    ".kppppppppk.",
};
static const char *const P_UP[13] = {
    "...kkkkkk...",
    "..krrrrrrk..",
    ".krrrrrrrrk.",
    ".krrrrrrrrk.",
    ".khhhhhhhhk.",
    ".khhhhhhhhk.",
    "..khhhhhhk..",
    "...kssssk...",
    ".kcccccccck.",
    "ksccccccccsk",
    "ksccccccccsk",
    ".kppppppppk.",
    ".kppppppppk.",
};
static const char *const P_SIDE[13] = {
    "...kkkkk....",
    "..krrrrrk...",
    ".krrrrrrrk..",
    ".kRRRRRRRRRk",
    ".khhsssssk..",
    ".khssskssk..",
    "..khsssssk..",
    "...kssssk...",
    "..kcccccck..",
    "..kccsscck..",
    "..kccsscck..",
    "..kppppppk..",
    "..kppppppk..",
};
static const char *const LEGS_STAND[3] = { "..ksk..ksk..", "..ksk..ksk..", "..kkk..kkk.." };
static const char *const LEGS_WALK1[3] = { "..ksk..ksk..", "..kkk..ksk..", ".......kkk.." };
static const char *const LEGS_WALK2[3] = { "..ksk..ksk..", "..ksk..kkk..", "..kkk......." };
static const char *const LEGS_SIDE0[3] = { "...ksk.ksk..", "...ksk.ksk..", "...kkk.kkk.." };
static const char *const LEGS_SIDE1[3] = { "..ksk...ksk.", ".ksk.....ksk", ".kkk.....kkk" };

/* dir: DIR_*, frame: 0 standing, 1/2 walking */
void draw_person(int x, int y, int dir, int frame, int scale, const Outfit *o)
{
    const char *const *body;
    const char *const *legs;
    int flip = 0, bob = (frame != 0) ? scale : 0;
    if (dir == DIR_DOWN) body = P_DOWN;
    else if (dir == DIR_UP) body = P_UP;
    else { body = P_SIDE; flip = (dir == DIR_LEFT); }
    if (dir == DIR_DOWN || dir == DIR_UP)
        legs = frame == 1 ? LEGS_WALK1 : frame == 2 ? LEGS_WALK2 : LEGS_STAND;
    else
        legs = frame ? LEGS_SIDE1 : LEGS_SIDE0;
    /* shadow */
    /* kept inside the 16-row sprite box so the FPGA sprite matches exactly */
    ellipse_fill(x + 6 * scale, y + 14 * scale, 5 * scale, scale, RGB(0, 2, 0));
    art(x, y + bob, body, 12, 13, flip, scale, o);   /* bob stays inside the 16-row sprite box */
    art(x, y + 13 * scale, legs, 12, 3, flip, scale, o);
}

static const char *const TROPHY[9] = {
    "kkkkkkkk",
    "gyyyyyyg",
    "ggyyyygg",
    ".gyyyyg.",
    "..gyyg..",
    "...gg...",
    "...gg...",
    "..kkkk..",
    ".kddddk.",
};
static const char *const TROPHY_OFF[9] = {
    "dddddddd",
    "dGGGGGGd",
    "ddGGGGdd",
    ".dGGGGd.",
    "..dGGd..",
    "...dd...",
    "...dd...",
    "..dddd..",
    ".dddddd.",
};

void draw_trophy(int x, int y, int lit)
{
    art(x, y, lit ? TROPHY : TROPHY_OFF, 8, 9, 0, 1, &OUTFIT_PLAYER);
}

void draw_trophy_big(int x, int y, int scale)
{
    art(x, y, TROPHY, 8, 9, 0, scale, &OUTFIT_PLAYER);
}

/* ------------------------------------------------------------ screenshot */
void screenshot(void)
{
    static int n;
    char path[64];
    FILE *f;
    int i;
    do {
        snprintf(path, sizeof(path), "/tmp/shot_%03d.ppm", n++);
    } while (access(path, F_OK) == 0 && n < 1000);
    f = fopen(path, "wb");
    if (!f) return;
    fprintf(f, "P6\n%d %d\n255\n", SCR_W, SCR_H);
    for (i = 0; i < SCR_W * SCR_H; i++) {
        uint8_t c = ((uint8_t *)fb)[i];
        unsigned char px[3];
        px[0] = (unsigned char)((c >> 5) * 255 / 7);
        px[1] = (unsigned char)(((c >> 2) & 7) * 255 / 7);
        px[2] = (unsigned char)((c & 3) * 255 / 3);
        fwrite(px, 1, 3, f);
    }
    fclose(f);
    fprintf(stderr, "saved %s\r\n", path);
}
