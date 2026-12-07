/* Overworld: a small town of sports buildings, explored tile by tile. */
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include "game.h"

#define MAP_W 32
#define MAP_H 24
#define TILE 16

enum { T_GRASS, T_FLOWER, T_PATH, T_TREE, T_WATER, T_BUILD, T_DOOR, T_SIGN,
       T_HALL_DOOR, T_FENCE };

typedef struct {
    int x, y, w, h;          /* in tiles */
    uint8_t roof, roof_dark;
    const char *name;
    const char *sign;
    int game;
} Building;

static const Building buildings[NUM_GAMES] = {
    { 3, 3, 7, 5, RGB(0, 5, 0), RGB(0, 3, 0), "STADIUM",
      "KICKOFF STADIUM\nSHOOT, THEN DEFEND. WIN IN 5 OR EXTRA.", 0 },
    { 22, 3, 7, 5, RGB(7, 3, 0), RGB(5, 1, 0), "HOOPS GYM",
      "HOOPS GYM\nSINK 5 OF 10 SHOTS TO WIN.", 1 },
    { 3, 14, 7, 5, RGB(0, 3, 3), RGB(0, 1, 2), "TENNIS",
      "RACKET CLUB\nWIN A RALLY MATCH TO 5 POINTS.", 2 },
    { 22, 14, 7, 5, RGB(6, 0, 1), RGB(4, 0, 0), "TRACK",
      "SPRINT ARENA\nWIN THE 100 METER DASH.", 3 },
};

typedef struct {
    int tx, ty, dir;
    Outfit look;
    const char *line;
} Npc;

static Npc npcs[] = {
    { 17, 10, DIR_DOWN, { RGB(7, 7, 0), RGB(0, 4, 0), RGB(0, 2, 0), RGB(1, 1, 0), RGB(6, 4, 2), RGB(0, 0, 2) },
      "COACH: WELCOME TO CHAMPION TOWN!\nEACH BUILDING HOLDS A SPORTS CHALLENGE.\nWIN ALL FOUR TROPHIES TO BECOME CHAMPION." },
    { 14, 13, DIR_LEFT, { RGB(7, 2, 3), RGB(4, 0, 2), RGB(2, 0, 1), RGB(0, 0, 0), RGB(5, 3, 1), RGB(2, 2, 1) },
      "KID: I SAW SOMEONE AIM FOR THE TOP CORNER\nAT THE STADIUM. THE KEEPER COULDN'T REACH!" },
    { 24, 11, DIR_UP, { RGB(2, 6, 3), RGB(5, 5, 5), RGB(3, 3, 3), RGB(6, 5, 1), RGB(7, 6, 3), RGB(1, 1, 2) },
      "RUNNER: AT THE TRACK, TAP LEFT AND RIGHT\nAS FAST AS YOU CAN. NEVER THE SAME KEY TWICE!" },
};
#define NUM_NPC ((int)(sizeof(npcs) / sizeof(npcs[0])))

static uint8_t map[MAP_H][MAP_W];
static int ptx, pty, pdir;          /* player tile & facing */
static int moving, mprog, mdx, mdy;  /* movement in progress */
static int step_count;
static int turn_lock;
static char dialog[256];
static int dialog_on;
static int hall_open, hall_level;
static int pending_game = -1;
static int celebrate;
int g_trophies;

void world_say(const char *msg)
{
    snprintf(dialog, sizeof(dialog), "%s", msg);
    dialog_on = 1;
}

static void set_rect(int x, int y, int w, int h, int t)
{
    int i, j;
    for (j = y; j < y + h; j++)
        for (i = x; i < x + w; i++)
            if (i >= 0 && i < MAP_W && j >= 0 && j < MAP_H)
                map[j][i] = (uint8_t)t;
}

void world_init(void)
{
    int i, x, y;
    static const int trees[][2] = {
        {11, 4}, {20, 4}, {11, 6}, {20, 6}, {4, 11}, {27, 11}, {2, 16}, {29, 16},
        {13, 2}, {18, 2}, {2, 5}, {29, 5}, {9, 12}, {22, 12}
    };
    memset(map, T_GRASS, sizeof(map));
    set_rect(0, 0, MAP_W, 2, T_TREE);
    set_rect(0, MAP_H - 2, MAP_W, 2, T_TREE);
    set_rect(0, 0, 1, MAP_H, T_TREE);
    set_rect(MAP_W - 1, 0, 1, MAP_H, T_TREE);

    set_rect(2, 9, 28, 1, T_PATH);
    set_rect(2, 20, 28, 1, T_PATH);
    set_rect(15, 7, 2, 14, T_PATH);

    /* pond */
    set_rect(10, 12, 4, 6, T_WATER);
    /* flower beds */
    for (y = 11; y <= 18; y++)
        for (x = 18; x <= 20; x++)
            if (((x * 7 + y * 13) % 5) < 2) map[y][x] = T_FLOWER;
    for (x = 2; x <= 29; x++)
        if (map[10][x] == T_GRASS && (x * 11 % 7) == 0) map[10][x] = T_FLOWER;

    for (i = 0; i < (int)(sizeof(trees) / sizeof(trees[0])); i++)
        map[trees[i][1]][trees[i][0]] = T_TREE;

    for (i = 0; i < NUM_GAMES; i++) {
        const Building *b = &buildings[i];
        int dx = b->x + b->w / 2;
        set_rect(b->x, b->y, b->w, b->h, T_BUILD);
        map[b->y + b->h - 1][dx] = T_DOOR;
        set_rect(dx, b->y + b->h, 1, (b->y < 9 ? 9 : 20) - (b->y + b->h), T_PATH);
        map[b->y + b->h][dx + 2] = T_SIGN;
    }
    /* The gallery doors face the central path. */
    set_rect(13, 6, 6, 1, T_PATH);
    set_rect(12, 2, 7, 4, T_BUILD);
    map[5][15] = T_HALL_DOOR;

    ptx = 15; pty = 11; pdir = DIR_DOWN;
    moving = 0;
    dialog_on = 0;
    hall_open = 0;
    world_say("COACH: HEY, NEW IN TOWN? COME TALK TO ME!\n(ARROWS/WASD MOVE, Z/SPACE TALK, ENTER OK)");
}

static int npc_at(int x, int y)
{
    int i;
    for (i = 0; i < NUM_NPC; i++)
        if (npcs[i].tx == x && npcs[i].ty == y) return i;
    return -1;
}

static int walkable(int x, int y)
{
    int t;
    if (x < 0 || y < 0 || x >= MAP_W || y >= MAP_H) return 0;
    t = map[y][x];
    if (npc_at(x, y) >= 0) return 0;
    return t == T_GRASS || t == T_FLOWER || t == T_PATH;
}

static int building_at(int x, int y)
{
    int i;
    for (i = 0; i < NUM_GAMES; i++) {
        const Building *b = &buildings[i];
        if (x >= b->x && x < b->x + b->w && y >= b->y && y < b->y + b->h) return i;
    }
    return -1;
}

static void sign_for(int x, int y)
{
    int i;
    for (i = 0; i < NUM_GAMES; i++) {
        const Building *b = &buildings[i];
        if (x == b->x + b->w / 2 + 2 && y == b->y + b->h) { world_say(b->sign); return; }
    }
}

static void enter_hall(void)
{
    hall_open = 1;
    hall_level = difficulty;
    audio_hall_theme(1);
}

static void interact(void)
{
    static const int dx[4] = { 0, 0, -1, 1 }, dy[4] = { 1, -1, 0, 0 };
    int fx = ptx + dx[pdir], fy = pty + dy[pdir], n, t;
    if (fx < 0 || fy < 0 || fx >= MAP_W || fy >= MAP_H) return;
    n = npc_at(fx, fy);
    if (n >= 0) {
        static const int opp[4] = { DIR_UP, DIR_DOWN, DIR_RIGHT, DIR_LEFT };
        npcs[n].dir = opp[pdir];
        if (n == 0 && g_trophies == (1 << NUM_GAMES) - 1)
            world_say("COACH: FOUR TROPHIES! I KNEW YOU HAD IT IN YOU.\nYOU ARE THE TRUE CHAMPION OF CHAMPION TOWN!");
        else
            world_say(npcs[n].line);
        return;
    }
    t = map[fy][fx];
    if (t == T_SIGN) sign_for(fx, fy);
    else if (t == T_HALL_DOOR) enter_hall();
    else if (t == T_DOOR) pending_game = buildings[building_at(fx, fy)].game;
    else if (t == T_WATER) world_say("THE POND IS CALM. A FISH JUMPS.");
}

int world_update(void)
{
    static const int dx[4] = { 0, 0, -1, 1 }, dy[4] = { 1, -1, 0, 0 };
    int g;

    if (hall_open) {
        if (key_pressed(K_LEFT) && hall_level > EASY) hall_level--;
        if (key_pressed(K_RIGHT) && hall_level < PRO) hall_level++;
        if (confirm_pressed() || key_pressed(K_B)) {
            hall_open = 0;
            pdir = DIR_DOWN;
            audio_hall_theme(0);
        }
        return -1;
    }
    if (dialog_on) {
        if (confirm_pressed() || key_pressed(K_B)) dialog_on = 0;
        return -1;
    }
    if (pending_game >= 0) {
        g = pending_game;
        pending_game = -1;
        return g;
    }
    if (moving) {
        mprog += key_held(K_B) ? 4 : 2;
        if (mprog >= TILE) {
            moving = 0;
            ptx += mdx; pty += mdy;
            step_count++;
        } else {
            return -1;
        }
    }
    if (turn_lock > 0) turn_lock--;

    if (confirm_pressed()) { interact(); return -1; }

    {
        int want = -1, d;
        if (key_held(K_UP)) want = DIR_UP;
        else if (key_held(K_DOWN)) want = DIR_DOWN;
        else if (key_held(K_LEFT)) want = DIR_LEFT;
        else if (key_held(K_RIGHT)) want = DIR_RIGHT;
        if (want < 0) return -1;
        d = want;
        if (d != pdir && key_pressed(d == DIR_UP ? K_UP : d == DIR_DOWN ? K_DOWN :
                                     d == DIR_LEFT ? K_LEFT : K_RIGHT) && !moving) {
            pdir = d;           /* tap turns in place */
            turn_lock = 5;
            return -1;
        }
        pdir = d;
        if (turn_lock > 0) return -1;
        {
            int nx = ptx + dx[d], ny = pty + dy[d];
            if (nx >= 0 && ny >= 0 && nx < MAP_W && ny < MAP_H &&
                map[ny][nx] == T_DOOR && d == DIR_UP) {
                return buildings[building_at(nx, ny)].game;
            }
            if (d == DIR_UP && ny >= 0 && map[ny][nx] == T_HALL_DOOR) {
                enter_hall();
                return -1;
            }
            if (walkable(nx, ny)) {
                moving = 1; mprog = 0; mdx = dx[d]; mdy = dy[d];
            }
        }
    }
    return -1;
}

void world_return(int game, int won)
{
    int i;
    for (i = 0; i < NUM_GAMES; i++) {
        const Building *b = &buildings[i];
        if (b->game == game) {
            ptx = b->x + b->w / 2;
            pty = b->y + b->h;
            pdir = DIR_DOWN;
            moving = 0;
        }
    }
    if (won && !(g_trophies & (1 << game))) {
        g_trophies |= 1 << game;
        if (g_trophies == (1 << NUM_GAMES) - 1) {
            celebrate = 1;
            world_say("ALL FOUR TROPHIES! THE WHOLE TOWN CHEERS!\nVISIT THE HALL OF FAME AT THE TOP\nOF TOWN TO SEE YOUR NAME IN GOLD.");
        } else {
            world_say("YOU EARNED A TROPHY! IT HAS BEEN SENT TO\nTHE HALL OF FAME AT THE TOP OF TOWN.");
        }
    }
}

/* ------------------------------------------------------------------ draw */
static uint32_t hash2(int x, int y)
{
    uint32_t h = ((uint32_t)x * 374761393u + (uint32_t)y * 668265263u);
    h = (h ^ (h >> 13)) * 1274126177u;
    return h ^ (h >> 16);
}

/* Tile detail repeats every 4x2 tiles so the FPGA tile set stays under 256. */
static uint32_t vhash(int tx, int ty) { return hash2(tx & 3, ty & 1); }

static void draw_grass(int sx, int sy, int tx, int ty)
{
    int i;
    uint32_t h = vhash(tx, ty);
    rect(sx, sy, TILE, TILE, RGB(1, 5, 0));
    for (i = 0; i < 5; i++) {
        int gx = sx + (int)((h >> (i * 6)) % 14) + 1, gy = sy + (int)((h >> (i * 5 + 3)) % 13) + 2;
        pset(gx, gy, RGB(0, 4, 0));
        pset(gx + 1, gy - 1, RGB(0, 4, 0));
        pset(gx + 2, gy, RGB(0, 4, 0));
    }
}

static void draw_tile(int t, int sx, int sy, int tx, int ty)
{
    int i;
    uint32_t h = vhash(tx, ty);
    switch (t) {
    case T_GRASS:
        draw_grass(sx, sy, tx, ty);
        break;
    case T_FLOWER:
        draw_grass(sx, sy, tx, ty);
        for (i = 0; i < 3; i++) {
            int fx = sx + 3 + (int)((h >> (i * 7)) % 10), fy = sy + 3 + (int)((h >> (i * 4 + 9)) % 10);
            uint8_t c = (i == 0) ? C_RED : (i == 1) ? C_YELLOW : RGB(7, 4, 3);
            pset(fx, fy - 1, c); pset(fx - 1, fy, c); pset(fx + 1, fy, c); pset(fx, fy + 1, c);
            pset(fx, fy, C_YELLOW);
        }
        break;
    case T_PATH:
        rect(sx, sy, TILE, TILE, RGB(6, 5, 2));
        for (i = 0; i < 4; i++)
            pset(sx + (int)((h >> (i * 7)) % 16), sy + (int)((h >> (i * 5 + 2)) % 16), RGB(5, 4, 1));
        break;
    case T_TREE:
        draw_grass(sx, sy, tx, ty);
        rect(sx + 6, sy + 10, 4, 6, C_BROWN);
        circle_fill(sx + 8, sy + 7, 7, RGB(0, 3, 0));
        circle_fill(sx + 6, sy + 5, 4, RGB(0, 4, 0));
        pset(sx + 5, sy + 3, RGB(1, 6, 0)); pset(sx + 6, sy + 3, RGB(1, 6, 0));
        break;
    case T_WATER: {
        /* static ripples: the FPGA tiles are captured once, so both versions match */
        int ph = (tx * 3 + ty) % 8;
        rect(sx, sy, TILE, TILE, RGB(0, 2, 3));
        rect(sx + ph, sy + 4, 5, 1, RGB(2, 5, 3));
        rect(sx + ((ph + 5) % 12), sy + 11, 4, 1, RGB(2, 5, 3));
        if (tx > 0 && map[ty][tx - 1] != T_WATER) rect(sx, sy, 2, TILE, RGB(5, 6, 3));
        if (tx < MAP_W - 1 && map[ty][tx + 1] != T_WATER) rect(sx + 14, sy, 2, TILE, RGB(5, 6, 3));
        if (ty > 0 && map[ty - 1][tx] != T_WATER) rect(sx, sy, TILE, 2, RGB(5, 6, 3));
        if (ty < MAP_H - 1 && map[ty + 1][tx] != T_WATER) rect(sx, sy + 14, TILE, 2, RGB(5, 6, 3));
        break; }
    case T_SIGN:
        draw_grass(sx, sy, tx, ty);
        rect(sx + 7, sy + 9, 2, 7, C_BROWN);
        rect(sx + 2, sy + 2, 12, 8, RGB(5, 3, 1));
        frame_rect(sx + 2, sy + 2, 12, 8, C_BROWN);
        rect(sx + 4, sy + 4, 8, 1, RGB(3, 2, 0));
        rect(sx + 4, sy + 6, 6, 1, RGB(3, 2, 0));
        break;
    case T_FENCE:
        draw_grass(sx, sy, tx, ty);
        rect(sx, sy + 6, TILE, 2, C_WHITE);
        rect(sx + 2, sy + 3, 2, 11, C_WHITE);
        rect(sx + 12, sy + 3, 2, 11, C_WHITE);
        break;
    default:
        break;
    }
}

static void draw_ball_icon(int game, int cx, int cy)
{
    switch (game) {
    case 0:  /* soccer ball */
        circle_fill(cx, cy, 6, C_WHITE);
        circle(cx, cy, 6, C_BLACK);
        circle_fill(cx, cy, 2, C_BLACK);
        pset(cx - 4, cy - 3, C_BLACK); pset(cx + 4, cy - 3, C_BLACK);
        pset(cx - 3, cy + 4, C_BLACK); pset(cx + 3, cy + 4, C_BLACK);
        break;
    case 1:  /* basketball */
        circle_fill(cx, cy, 6, C_ORANGE);
        circle(cx, cy, 6, C_BLACK);
        line(cx - 6, cy, cx + 6, cy, C_BLACK);
        line(cx, cy - 6, cx, cy + 6, C_BLACK);
        break;
    case 2:  /* tennis ball */
        circle_fill(cx, cy, 6, RGB(6, 7, 0));
        circle(cx, cy, 6, RGB(3, 4, 0));
        line(cx - 4, cy - 4, cx - 1, cy + 4, C_WHITE);
        line(cx + 1, cy - 4, cx + 4, cy + 4, C_WHITE);
        break;
    default: /* stopwatch */
        circle_fill(cx, cy + 1, 6, C_LGREY);
        circle(cx, cy + 1, 6, C_BLACK);
        rect(cx - 1, cy - 8, 3, 3, C_BLACK);
        line(cx, cy + 1, cx + 3, cy - 2, C_RED);
        break;
    }
}

static void draw_building(const Building *b, int camx, int camy)
{
    int x = b->x * TILE - camx, y = b->y * TILE - camy;
    int w = b->w * TILE, h = b->h * TILE;
    int roof_h = 34, i;
    int doorx = x + (b->w / 2) * TILE;

    if (x > SCR_W || y > SCR_H || x + w < 0 || y + h < 0) return;
    /* walls */
    rect(x + 2, y + roof_h, w - 4, h - roof_h, RGB(6, 6, 2));
    rect(x + 2, y + h - 4, w - 4, 4, RGB(4, 4, 1));
    frame_rect(x + 2, y + roof_h, w - 4, h - roof_h, RGB(3, 3, 1));
    /* windows */
    for (i = 0; i < b->w; i++) {
        int wx = x + i * TILE + 3;
        if (i == b->w / 2 || i == 0 || i == b->w - 1) continue;
        rect(wx, y + roof_h + 8, 10, 10, RGB(1, 4, 3));
        frame_rect(wx, y + roof_h + 8, 10, 10, RGB(3, 3, 1));
        rect(wx + 1, y + roof_h + 9, 3, 2, RGB(5, 7, 3));
    }
    /* roof */
    rect(x, y + 4, w, roof_h - 4, b->roof);
    for (i = y + 8; i < y + roof_h - 2; i += 5)
        rect(x, i, w, 1, b->roof_dark);
    rect(x - 2, y + roof_h - 4, w + 4, 4, b->roof_dark);
    rect(x + 6, y, w - 12, 4, b->roof_dark);
    text_shadow(x + (w - text_width(b->name, 1)) / 2, y + 12, b->name, C_WHITE, 1);
    /* sport emblem above the door */
    rect(doorx - 2, y + roof_h + 2, 20, 18, C_WHITE);
    frame_rect(doorx - 2, y + roof_h + 2, 20, 18, RGB(3, 3, 1));
    draw_ball_icon(b->game, doorx + 8, y + roof_h + 11);
    /* door */
    rect(doorx + 1, y + h - 16, 14, 16, RGB(2, 1, 0));
    rect(doorx + 3, y + h - 14, 10, 14, RGB(4, 2, 0));
    rect(doorx + 7, y + h - 14, 1, 14, RGB(2, 1, 0));
    pset(doorx + 11, y + h - 7, C_YELLOW);
    if (g_trophies & (1 << b->game))
        draw_trophy(x + w - 14, y + roof_h + 2, 1);
}

static void draw_hall(int camx, int camy)
{
    int x = 12 * TILE - camx, y = 2 * TILE - camy;
    int i;
    /* Limestone portico, dark double doors and a gold-lettered frieze. */
    rect(x + 3, y + 16, 106, 46, RGB(4,4,2));
    for (i = 0; i < 13; i++)
        rect(x + 56 - i*4, y + i, 1 + i*8, 1, RGB(2,2,2));
    draw_trophy(x + 51, y + 3, 1);
    rect(x, y + 14, 112, 14, RGB(0,1,1));
    rect(x, y + 14, 112, 1, C_GOLD);
    text_shadow(x + (112-text_width("HALL OF FAME",1))/2, y + 18, "HALL OF FAME", C_GOLD, 1);
    for (i = 0; i < 4; i++) {
        int col = x + 8 + i*29;
        rect(col, y + 29, 8, 28, C_LGREY);
        rect(col + 5, y + 29, 2, 28, C_GREY);
        rect(col - 2, y + 28, 12, 3, C_WHITE);
        rect(col - 2, y + 56, 12, 3, C_WHITE);
    }
    rect(x + 48, y + 37, 16, 24, RGB(2,1,0));
    rect(x + 55, y + 38, 1, 23, C_GOLD);
    rect(x + 3, y + 60, 106, 4, C_LGREY);
    rect(x + 48, y + 60, 16, 4, RGB(5,1,0));
}

/* Camera (top-left of the view in map pixels) and player pixel position. */
static void camera(int *camx, int *camy, int *ppx, int *ppy)
{
    int off = moving ? mprog : 0;
    int px = ptx * TILE + mdx * off * moving;
    int py = pty * TILE + mdy * off * moving;
    int cx = px + 8 - SCR_W / 2, cy = py + 8 - SCR_H / 2;
    if (cx < 0) cx = 0;
    if (cy < 0) cy = 0;
    if (cx > MAP_W * TILE - SCR_W) cx = MAP_W * TILE - SCR_W;
    if (cy > MAP_H * TILE - SCR_H) cy = MAP_H * TILE - SCR_H;
    *camx = cx; *camy = cy; *ppx = px; *ppy = py;
}

void world_camera(int *camx, int *camy)
{
    int px, py;
    camera(camx, camy, &px, &py);
}

/* Static scenery only: tiles, statue, buildings. */
void world_draw_map(int camx, int camy)
{
    int tx, ty, i;
    for (ty = camy / TILE; ty <= (camy + SCR_H) / TILE && ty < MAP_H; ty++)
        for (tx = camx / TILE; tx <= (camx + SCR_W) / TILE && tx < MAP_W; tx++) {
            int t = map[ty][tx];
            int sx = tx * TILE - camx, sy = ty * TILE - camy;
            if (t == T_BUILD || t == T_DOOR || t == T_HALL_DOOR) draw_grass(sx, sy, tx, ty);
            else draw_tile(t, sx, sy, tx, ty);
        }
    draw_hall(camx, camy);
    for (i = 0; i < NUM_GAMES; i++)
        draw_building(&buildings[i], camx, camy);
}

int world_map_w(void) { return MAP_W; }
int world_map_h(void) { return MAP_H; }

/* People on the map, in map pixel coordinates (top-left of the 12x16 body). */
static int bench_people = 8;

void world_bench_people(int count) { bench_people = count; }

int world_sprites(WSprite *s, int max)
{
    int i, n = 0, camx, camy, px, py;
    camera(&camx, &camy, &px, &py);
    for (i = 0; i < NUM_NPC && n < max; i++, n++) {
        s[n].x = npcs[i].tx * TILE + 2;
        s[n].y = npcs[i].ty * TILE - 2 - ((npcs[i].dir == DIR_DOWN && (g_tick / 40 + i) % 2) ? 1 : 0);
        s[n].dir = npcs[i].dir; s[n].frame = 0; s[n].look = &npcs[i].look; s[n].id = i + 1;
    }
    if (n < max) {
        s[n].x = px + 2; s[n].y = py - 2; s[n].dir = pdir;
        s[n].frame = moving ? ((mprog < 8) ? 1 + (step_count & 1) : 0) : 0;
        s[n].look = &OUTFIT_PLAYER; s[n].id = 0;
        n++;
    }
    return n < bench_people ? n : bench_people;
}

/* HUD, door hint, dialog and confetti, drawn on top of whatever is in fb. */
void world_draw_overlay(void)
{
    int i;
    if (hall_open) { records_draw(hall_level); return; }
    if (celebrate) {
        for (i = 0; i < 40; i++) {
            uint32_t h = hash2(i, 7);
            int cx = (int)(h % SCR_W);
            int cy = (int)((h >> 9) % 400 + g_tick * (1 + (h >> 20) % 2)) % (SCR_H + 20) - 10;
            static const uint8_t cc[] = { C_RED, C_YELLOW, C_CYAN, C_PINK, C_GREEN, C_WHITE };
            rect(cx, cy, 2, 2, cc[i % 6]);
        }
    }
    rect(4, 4, 66, 15, RGB(0, 0, 1));
    frame_rect(4, 4, 66, 15, C_WHITE);
    for (i = 0; i < NUM_GAMES; i++)
        draw_trophy(8 + i * 15, 7, (g_trophies >> i) & 1);
    if (input_keyboards() == 0 && (g_tick / 30) % 2 == 0 && !dialog_on)
        text_shadow(SCR_W - text_width("NO USB KEYBOARD", 1) - 4, 6, "NO USB KEYBOARD", C_YELLOW, 1);
    if (!dialog_on && !moving && pdir == DIR_UP && pty > 0 && (map[pty - 1][ptx] == T_DOOR || map[pty - 1][ptx] == T_HALL_DOOR)) {
        rect(0, SCR_H - 16, SCR_W, 16, RGB(0, 0, 1));
        text_center(SCR_H - 12, "PRESS UP OR Z TO ENTER", C_YELLOW, 1);
    }
    if (dialog_on) {
        panel(6, SCR_H - 52, SCR_W - 12, 48);
        text(14, SCR_H - 44, dialog, C_WHITE, 1);
        if ((g_tick / 20) % 2) {
            int ax = SCR_W - 20, ay = SCR_H - 14;
            rect(ax, ay, 7, 1, C_WHITE); rect(ax + 1, ay + 1, 5, 1, C_WHITE);
            rect(ax + 2, ay + 2, 3, 1, C_WHITE); rect(ax + 3, ay + 3, 1, 1, C_WHITE);
        }
    }
}

/* Rows at the bottom of the screen the overlay is using (door hint, dialog). */
int world_bottom_used(void)
{
    if (hall_open) return SCR_H;
    if (dialog_on) return 52;
    if (!moving && pdir == DIR_UP && pty > 0 && (map[pty - 1][ptx] == T_DOOR || map[pty - 1][ptx] == T_HALL_DOOR)) return 16;
    return 0;
}

/* Changes whenever the overlay's content changes (so FPGA mode can skip
 * re-uploading an unchanged overlay). */
unsigned world_overlay_key(void)
{
    unsigned k = (unsigned)g_trophies * 7u + (unsigned)dialog_on * 131u + (unsigned)celebrate * 977u;
    if (hall_open) return 0xf0000000u + hall_level;
    k += (input_keyboards() == 0 && !dialog_on) ? (unsigned)((g_tick / 30) % 2) * 5u : 0u;
    k += (!dialog_on && !moving && pdir == DIR_UP && pty > 0 && (map[pty - 1][ptx] == T_DOOR || map[pty - 1][ptx] == T_HALL_DOOR)) ? 11u : 0u;
    if (dialog_on) k += (unsigned)((g_tick / 20) % 2) * 13u + (unsigned)(uintptr_t)dialog[0] * 17u + (unsigned)strlen(dialog) * 19u;
    if (celebrate) k += (unsigned)g_tick * 23u;
    return k;
}

void world_draw(void)
{
    int camx, camy, i, n;
    WSprite s[8];
    world_camera(&camx, &camy);
    world_draw_map(camx, camy);
    n = world_sprites(s, 8);
    for (i = 0; i < n; i++)
        draw_person(s[i].x - camx, s[i].y - camy, s[i].dir, s[i].frame, 1, s[i].look);
    world_draw_overlay();
}
/* Benchmark helper: walk the player back and forth along the main path. */
void world_bench_walk(int frame)
{
    int step = frame / 8, lap = step % 52;
    dialog_on = 0;
    pty = 9;
    moving = 1;
    mprog = (frame % 8) * 2;
    mdy = 0;
    if (lap < 26) { ptx = 2 + lap; mdx = 1; pdir = DIR_RIGHT; }
    else { ptx = 28 - (lap - 26); mdx = -1; pdir = DIR_LEFT; }
    step_count = step;
}