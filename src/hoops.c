/* Hoops Gym: side-view free shooting. UP/DOWN set angle, Z shoots with the
 * power shown on the swinging meter. */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include "game.h"

#define FLOOR_Y 206
#define RIM_Y 100
#define RIM_L 238
#define RIM_R 266
#define BOARD_X 270
#define BOARD_TOP 50
#define BALL_R 5
#define GRAV 0.15f
#define SHOTS 10

static const struct {
    float meter;        /* power meter speed */
    int near, far;      /* how close / far the shooting spot can be */
    int need;           /* baskets needed out of SHOTS */
    int guide;          /* 2 = full predicted arc, 1 = short aim line, 0 = nothing */
    int dots;
} LV[4] = {
    /* EASY   */ { 0.8f, 150, 110, 4, 2, 14 },
    /* MEDIUM */ { 1.3f, 150,  70, 5, 1,  4 },
    /* HARD   */ { 1.9f, 130,  40, 6, 1,  2 },
    /* PRO    */ { 2.6f, 110,  20, 7, 0,  0 },
};
#define NEED (LV[difficulty].need)

enum { READY, FLIGHT, SHOW };

static int phase, shot, made, timer, scored, angle;
static float power, pdir, bx, by, vx, vy;
static int sx;
static const char *msg;

static void new_shot(void)
{
    phase = READY;
    sx = rnd(LV[difficulty].far, LV[difficulty].near);
    power = 0; pdir = LV[difficulty].meter;
    msg = 0;
}

static void hoops_start(void)
{
    shot = made = 0;
    angle = 55;
    new_shot();
}

static void bounce_point(float px, float py)
{
    float dx = bx - px, dy = by - py, d2 = dx * dx + dy * dy;
    if (d2 < BALL_R * BALL_R && d2 > 0.01f) {
        float d = sqrtf(d2), nx = dx / d, ny = dy / d;
        float dot = vx * nx + vy * ny;
        if (dot < 0) {
            if (dot < -0.4f) audio_play(SND_RIM);
            vx -= 1.7f * dot * nx;
            vy -= 1.7f * dot * ny;
            vx *= 0.85f; vy *= 0.85f;
        }
        bx = px + nx * BALL_R;
        by = py + ny * BALL_R;
    }
}

static int hoops_update(void)
{
    switch (phase) {
    case READY:
        if (key_held(K_UP) && angle < 75 && (g_tick & 1)) angle++;
        if (key_held(K_DOWN) && angle > 35 && (g_tick & 1)) angle--;
        power += pdir;
        if (power >= 100) { power = 100; pdir = -pdir; }
        if (power <= 0) { power = 0; pdir = -pdir; }
        if (confirm_pressed()) {
            float v = 4.0f + power * 0.04f, a = angle * 3.14159f / 180;
            bx = sx + 18; by = 166;
            vx = v * cosf(a); vy = -v * sinf(a);
            scored = 0; timer = 0;
            phase = FLIGHT;
            audio_play(SND_SWING);
        }
        break;
    case FLIGHT: {
        float oy = by;
        int i;
        for (i = 0; i < 2; i++) {           /* two half steps for stabler collisions */
            float old_x = bx;
            vy += GRAV / 2;
            bx += vx / 2; by += vy / 2;
            bounce_point(RIM_L, RIM_Y);
            bounce_point(RIM_R, RIM_Y);
            if (!scored && old_x < BOARD_X && bx >= BOARD_X && by + BALL_R < BOARD_TOP) {
                msg = "OUT OVER BOARD";
                audio_play(SND_GROAN);
                phase = SHOW; timer = 60;
                return 0;
            }
            if (old_x < BOARD_X && bx + BALL_R >= BOARD_X &&
                by + BALL_R >= BOARD_TOP && by - BALL_R < 112 && vx > 0) {
                bx = BOARD_X - BALL_R; vx = -vx * 0.6f;
                audio_play(SND_BOUNCE);
            }
            if (by + BALL_R > FLOOR_Y) {
                if (vy > 1.2f) audio_play(SND_BOUNCE);
                by = FLOOR_Y - BALL_R; vy = -vy * 0.55f; vx *= 0.8f;
            }
        }
        if (!scored && oy < RIM_Y && by >= RIM_Y && vy > 0 && bx > RIM_L + 2 && bx < RIM_R - 2) {
            audio_play(SND_NET);
            scored = 1; made++;
        }
        timer++;
        if (timer > 200 || bx < -10 || bx > SCR_W + 10 ||
            (by > FLOOR_Y - BALL_R - 1 && fabsf(vy) < 0.6f && timer > 60) || (scored && timer > 0 && by > 180)) {
            msg = scored ? "BUCKET!" : "MISS";
            audio_play(scored ? SND_CROWD : SND_GROAN);
            phase = SHOW; timer = 60;
        }
        break; }
    case SHOW:
        if (--timer <= 0 || (timer < 40 && confirm_pressed())) {
            shot++;
            if (made >= NEED || made + (SHOTS - shot) < NEED) {
                snprintf(g_result, sizeof(g_result), "YOU MADE %d OF %d SHOTS.", made, shot);
                records_finish(SPORT_HOOPS, made, shot, made >= NEED);
                return made >= NEED ? 1 : 2;
            }
            new_shot();
        }
        break;
    }
    return 0;
}

/* ------------------------------------------------------------------ drawing
 * Three layers, like soccer.c: the gym is the FPGA tile background; the
 * shooter, aim dots, ball and power meter are FPGA sprites; the score box,
 * angle panel and messages are the overlay. hoops_draw() (the ARM path)
 * draws the same layers in the same order. */
enum { OBJ_SHOOTER = 1, OBJ_DOT, OBJ_BALL, OBJ_METER, OBJ_BAR = 10 /* + colour 0..2 */,
       OBJ_BAR_LOW = 20 /* + height 1..15 */ };
static const uint8_t BAR_C[3] = { C_GREEN, C_YELLOW, C_RED };

static void hoops_draw_bg(int v, int camx)
{
    (void)camx;
    int i;
    (void)v;
    /* back wall and crowd banner */
    rect(0, 0, SCR_W, FLOOR_Y, RGB(1, 1, 2));
    for (i = 0; i < SCR_W; i += 32) rect(i, 0, 16, 40, RGB(2, 1, 2));
    rect(0, 40, SCR_W, 4, C_ORANGE);
    text_shadow(10, 26, "HOOPS GYM", C_WHITE, 1);
    /* wooden floor */
    rect(0, FLOOR_Y, SCR_W, SCR_H - FLOOR_Y, RGB(6, 4, 1));
    for (i = 0; i < SCR_W; i += 24) rect(i, FLOOR_Y, 1, SCR_H - FLOOR_Y, RGB(5, 3, 1));
    rect(0, FLOOR_Y, SCR_W, 2, RGB(4, 2, 0));
    /* free-throw markers */
    for (i = 40; i <= 160; i += 20) rect(i, FLOOR_Y + 4, 2, 4, C_WHITE);

    /* hoop: pole, backboard, rim, net */
    rect(BOARD_X + 10, 100, 6, FLOOR_Y - 100, C_GREY);
    rect(BOARD_X + 4, 96, 16, 4, C_GREY);
    rect(BOARD_X, BOARD_TOP, 5, 62, C_WHITE);
    frame_rect(BOARD_X, BOARD_TOP, 5, 62, C_DGREY);
    rect(RIM_L, RIM_Y - 1, RIM_R - RIM_L + 4, 3, C_RED);
    for (i = 0; i <= 4; i++) {
        int x0 = RIM_L + i * 7, x1 = RIM_L + 6 + i * 4;
        line(x0, RIM_Y + 2, x1, RIM_Y + 20, C_WHITE);
    }
    line(RIM_L + 6, RIM_Y + 20, RIM_L + 22, RIM_Y + 20, C_WHITE);
}

static int hoops_bg_variant(void) { return 0; }

static void hoops_draw_obj(int kind, int x, int y)
{
    static const Outfit baller = { RGB(7, 3, 0), RGB(0, 0, 2), RGB(0, 0, 1), RGB(1, 0, 0), RGB(5, 3, 1), RGB(0, 0, 2) };
    if (kind == OBJ_SHOOTER) draw_person(x, y, DIR_RIGHT, 0, 2, &baller);
    else if (kind == OBJ_DOT) circle_fill(x, y, 1, C_YELLOW);
    else if (kind == OBJ_BALL) {
        circle_fill(x, y, BALL_R, C_ORANGE);
        circle(x, y, BALL_R, C_BLACK);
        line(x - BALL_R, y, x + BALL_R, y, C_BLACK);
    } else if (kind == OBJ_METER) {
        rect(x, y, 14, 104, RGB(0, 0, 1));
        frame_rect(x, y, 14, 104, C_WHITE);
    } else if (kind >= OBJ_BAR && kind < OBJ_BAR + 3) rect(x, y, 10, 16, BAR_C[kind - OBJ_BAR]);
    else if (kind > OBJ_BAR_LOW && kind < OBJ_BAR_LOW + 16) rect(x, y, 10, kind - OBJ_BAR_LOW, C_GREEN);
}

#define ADD(k, ax, ay) do { if (n < max) { o[n].kind = (k); o[n].x = (ax); o[n].y = (ay); n++; } } while (0)

static int hoops_objects(SceneObj *o, int max)
{
    int n = 0, i;
    ADD(OBJ_SHOOTER, sx, FLOOR_Y - 32);
    if (phase == READY) {
        float a = angle * 3.14159f / 180;
        bx = sx + 18; by = 166;
        if (LV[difficulty].guide == 2) {
            /* Easy: show where the ball would go with the current power. */
            float v = 4.0f + power * 0.04f, x = bx, y = by, dx = v * cosf(a), dy = -v * sinf(a);
            int step;
            for (step = 1; step <= LV[difficulty].dots * 4 && y < FLOOR_Y && x < BOARD_X; step++) {
                dy += GRAV; x += dx; y += dy;
                if (step % 4 == 0) ADD(OBJ_DOT, (int)x, (int)y);
            }
        } else
            for (i = 1; i <= LV[difficulty].dots; i++)
                ADD(OBJ_DOT, (int)(bx + cosf(a) * i * 9), (int)(by - sinf(a) * i * 9));
    }
    ADD(OBJ_BALL, (int)bx, (int)by);
    ADD(OBJ_METER, 4, 50);
    {   /* power bar: rect(6, 152 - h, 10, h) as 16-row blocks */
        int h = (int)power, c = h > 75 ? 2 : h > 40 ? 1 : 0;
        if (h >= 16) {
            for (i = 16; i <= h; i += 16) ADD(OBJ_BAR + c, 6, 152 - i);
            if (h % 16) ADD(OBJ_BAR + c, 6, 152 - h);
        } else if (h > 0) ADD(OBJ_BAR_LOW + h, 6, 152 - h);
    }
    return n;
}

static void hoops_draw_overlay(void)
{
    char buf[48];
    text(4, 158, "PWR", C_WHITE, 1);
    snprintf(buf, sizeof(buf), "SHOT %d/%d  MADE %d/%d", shot + (shot < SHOTS ? 1 : 0), SHOTS, made, NEED);
    rect(SCR_W - 146, 4, 142, 16, RGB(0, 0, 1));
    frame_rect(SCR_W - 146, 4, 142, 16, C_WHITE);
    text(SCR_W - 140, 9, buf, C_WHITE, 1);
    if (phase == READY) {
        snprintf(buf, sizeof(buf), "ANGLE %d  UP/DOWN  Z: SHOOT", angle);
        panel(40, 214, 240, 22);
        text_center(222, buf, C_WHITE, 1);
    }
    if (phase == SHOW && msg)
        text_center(70, msg, scored ? C_YELLOW : C_RED, 3);
}

static unsigned hoops_overlay_key(void)
{
    unsigned k = 2166136261u;
#define MIX(v) (k = (k ^ (unsigned)(v)) * 16777619u)
    MIX(shot); MIX(made); MIX(difficulty); MIX(phase == READY); MIX(angle);
    MIX(phase == SHOW); MIX(scored); MIX((unsigned)(uintptr_t)msg);
#undef MIX
    return k;
}

static void hoops_draw(void)
{
    SceneObj o[SCENE_MAX_OBJS];
    int n = hoops_objects(o, SCENE_MAX_OBJS), i;
    hoops_draw_bg(0, 0);
    for (i = 0; i < n; i++) hoops_draw_obj(o[i].kind, o[i].x, o[i].y);
    hoops_draw_overlay();
}

static const Scene HOOPS_SCENE = {
    1, hoops_draw_bg, hoops_bg_variant, hoops_objects, hoops_draw_obj,
    hoops_draw_overlay, hoops_overlay_key
};

const Minigame GAME_HOOPS = {
    "HOOPS SHOOTOUT",
    "UP / DOWN CHANGES YOUR SHOOTING ANGLE.\n"
    "THE POWER METER ON THE LEFT SWINGS UP\n"
    "AND DOWN. PRESS Z TO SHOOT.\n"
    "OVER THE BACKBOARD IS OUT.\n\n"
    "MAKE ENOUGH OF 10 SHOTS TO WIN.",
    hoops_start, hoops_update, hoops_draw,
    { "NEED 4/10, CLOSE SPOTS, ARC PREVIEW",
      "NEED 5/10, MID RANGE, AIM LINE",
      "NEED 6/10, LONG SHOTS, FAST METER",
      "NEED 7/10, DEEP SHOTS, NO GUIDE" },
    &HOOPS_SCENE
};
