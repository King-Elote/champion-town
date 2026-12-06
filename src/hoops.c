/* Hoops Gym: side-view free shooting. UP/DOWN set angle, Z shoots with the
 * power shown on the swinging meter. */
#include <math.h>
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
#define NEED 5

enum { READY, FLIGHT, SHOW };

static int phase, shot, made, timer, scored, angle;
static float power, pdir, bx, by, vx, vy;
static int sx;
static const char *msg;

static void new_shot(void)
{
    phase = READY;
    sx = rnd(30, 150);
    power = 0; pdir = 0.9f + 0.4f * difficulty;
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
                phase = SHOW; timer = 60;
                return 0;
            }
            if (old_x < BOARD_X && bx + BALL_R >= BOARD_X &&
                by + BALL_R >= BOARD_TOP && by - BALL_R < 112 && vx > 0) {
                bx = BOARD_X - BALL_R; vx = -vx * 0.6f;
            }
            if (by + BALL_R > FLOOR_Y) { by = FLOOR_Y - BALL_R; vy = -vy * 0.55f; vx *= 0.8f; }
        }
        if (!scored && oy < RIM_Y && by >= RIM_Y && vy > 0 && bx > RIM_L + 2 && bx < RIM_R - 2) {
            audio_play(SND_NET);
            scored = 1; made++;
        }
        timer++;
        if (timer > 200 || bx < -10 || bx > SCR_W + 10 ||
            (by > FLOOR_Y - BALL_R - 1 && fabsf(vy) < 0.6f && timer > 60) || (scored && timer > 0 && by > 180)) {
            msg = scored ? "BUCKET!" : "MISS";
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

static void hoops_draw(void)
{
    int i;
    char buf[48];
    static const Outfit baller = { RGB(7, 3, 0), RGB(0, 0, 2), RGB(0, 0, 1), RGB(1, 0, 0), RGB(5, 3, 1), RGB(0, 0, 2) };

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

    /* shooter */
    draw_person(sx, FLOOR_Y - 32, DIR_RIGHT, 0, 2, &baller);

    /* ball */
    if (phase == READY) {
        float a = angle * 3.14159f / 180;
        bx = sx + 18; by = 166;
        for (i = 1; i <= 4; i++)
            circle_fill((int)(bx + cosf(a) * i * 9), (int)(by - sinf(a) * i * 9), 1, C_YELLOW);
    }
    circle_fill((int)bx, (int)by, BALL_R, C_ORANGE);
    circle((int)bx, (int)by, BALL_R, C_BLACK);
    line((int)bx - BALL_R, (int)by, (int)bx + BALL_R, (int)by, C_BLACK);

    /* HUD */
    rect(4, 50, 14, 104, RGB(0, 0, 1));
    frame_rect(4, 50, 14, 104, C_WHITE);
    {
        int h = (int)power;
        uint8_t c = h > 75 ? C_RED : h > 40 ? C_YELLOW : C_GREEN;
        rect(6, 152 - h, 10, h, c);
    }
    text(4, 158, "PWR", C_WHITE, 1);
    snprintf(buf, sizeof(buf), "SHOT %d/%d  MADE %d", shot + (shot < SHOTS ? 1 : 0), SHOTS, made);
    rect(SCR_W - 132, 4, 128, 16, RGB(0, 0, 1));
    frame_rect(SCR_W - 132, 4, 128, 16, C_WHITE);
    text(SCR_W - 126, 9, buf, C_WHITE, 1);
    if (phase == READY) {
        snprintf(buf, sizeof(buf), "ANGLE %d  UP/DOWN  Z: SHOOT", angle);
        panel(40, 214, 240, 22);
        text_center(222, buf, C_WHITE, 1);
    }
    if (phase == SHOW && msg)
        text_center(70, msg, scored ? C_YELLOW : C_RED, 3);
}

const Minigame GAME_HOOPS = {
    "HOOPS SHOOTOUT",
    "UP / DOWN CHANGES YOUR SHOOTING ANGLE.\n"
    "THE POWER METER ON THE LEFT SWINGS UP\n"
    "AND DOWN. PRESS Z TO SHOOT.\n"
    "OVER THE BACKBOARD IS OUT.\n\n"
    "MAKE 5 OF 10 SHOTS TO WIN.",
    hoops_start, hoops_update, hoops_draw
};
