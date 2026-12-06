/* Kickoff Stadium: penalty shootout. Lock aim left/right, then height. */
#include <math.h>
#include <stdio.h>
#include "game.h"

#define GOAL_L 70
#define GOAL_R 250
#define GOAL_T 50
#define GOAL_B 130
#define SHOTS 5


enum { AIM_X, AIM_Y, DEFEND, FLY, SHOW };

static int phase, shot, goals, timer, opponent, defending, last_goal;
static float aim_x, aim_y, t_aim, bx, by, br, kx, ktarget, kdive, flyt;
static const char *msg;

static void reset_shot(void)
{
    phase = defending ? DEFEND : AIM_X;
    t_aim = (float)rnd(0, 628) / 100.0f;
    aim_x = 160; aim_y = 90;
    bx = 160; by = 205; br = 8;
    kx = 160; kdive = 0;
    flyt = 0;
    if (defending) {
        aim_x = 105 + 55 * rnd(0, 2);
        aim_y = rnd(76, 115);
        ktarget = 160;
        timer = 80 - difficulty * 12;
    }
    msg = 0;
}

static void soccer_start(void)
{
    shot = goals = opponent = defending = last_goal = 0;
    reset_shot();
}

static int zone(float x) { return x < 130 ? -1 : x > 190 ? 1 : 0; }

static int soccer_update(void)
{
    float spd = 0.037f + difficulty * 0.012f + (shot < SHOTS ? shot : SHOTS) * 0.006f;
    switch (phase) {
    case AIM_X:
        t_aim += spd;
        aim_x = 160 + sinf(t_aim) * 112;
        if (confirm_pressed()) { phase = AIM_Y; t_aim = 0; }
        break;
    case AIM_Y:
        t_aim += spd * 1.2f;
        aim_y = 90 - sinf(t_aim) * 58;            /* 32 .. 148, top first */
        if (aim_y > GOAL_B - 6) aim_y = GOAL_B - 6;
        if (confirm_pressed()) {
            int z = zone(aim_x);
            int guess = rnd(0, 99) < 22 + difficulty * 12 ? z : rnd(-1, 1);
            ktarget = guess < 0 ? 105 : guess > 0 ? 215 : 160;
            audio_play(SND_KICK);
            phase = FLY; flyt = 0;
        }
        break;
    case DEFEND:
        if (key_pressed(K_LEFT)) ktarget = 105;
        if (key_pressed(K_RIGHT)) ktarget = 215;
        if (key_pressed(K_DOWN)) ktarget = 160;
        if (--timer <= 0 || confirm_pressed()) {
            audio_play(SND_KICK);
            phase = FLY;
            flyt = 0;
        }
        break;
    case FLY:
        flyt += 1.0f / 32;
        if (flyt > 1) flyt = 1;
        bx = 160 + (aim_x - 160) * flyt;
        by = 205 + (aim_y - 205) * flyt - sinf(flyt * 3.14159f) * 22;
        br = 8 - 4 * flyt;
        if (flyt > 0.25f) {
            kx += (ktarget - kx) * 0.18f;
            kdive = (ktarget == 160) ? 0 : (flyt - 0.25f) / 0.75f;
        }
        if (flyt >= 1) {
            int in = aim_x > GOAL_L + 4 && aim_x < GOAL_R - 4 && aim_y > GOAL_T + 4;
            float reach = ktarget == 160 ? 22 : 36;
            float top = ktarget == 160 ? 70 : 64;
            last_goal = in && !(fabsf(aim_x - kx) < reach && aim_y > top);
            if (defending) {
                opponent += last_goal;
                msg = last_goal ? "THEY SCORE!" : "YOUR SAVE!";
            } else {
                goals += last_goal;
                msg = last_goal ? "GOAL!" : in ? "SAVED!" : "MISSED!";
            }
            audio_play(SND_CROWD);
            phase = SHOW; timer = 80;
        }
        break;
    case SHOW:
        if (--timer <= 0 || (timer < 60 && confirm_pressed())) {
            if (defending) {
                shot++;
                if (shot >= SHOTS && goals != opponent) {
                    snprintf(g_result, sizeof(g_result), "FINAL: YOU %d - %d CPU.", goals, opponent);
                    records_finish(SPORT_SOCCER, goals, opponent, goals > opponent);
                    return goals > opponent ? 1 : 2;
                }
            }
            defending = !defending;
            reset_shot();
        }
        break;
    }
    return 0;
}

static void draw_keeper(void)
{
    const uint8_t shirt = C_PURPLE, glove = C_YELLOW;
    int x = (int)kx;
    if (kdive < 0.2f) {
        rect(x - 8, GOAL_B - 30, 16, 18, shirt);
        rect(x - 7, GOAL_B - 12, 5, 12, C_BLACK);
        rect(x + 2, GOAL_B - 12, 5, 12, C_BLACK);
        circle_fill(x, GOAL_B - 36, 6, C_SKIN);
        line(x - 8, GOAL_B - 28, x - 16, GOAL_B - 40, shirt);
        line(x + 8, GOAL_B - 28, x + 16, GOAL_B - 40, shirt);
        circle_fill(x - 16, GOAL_B - 41, 3, glove);
        circle_fill(x + 16, GOAL_B - 41, 3, glove);
    } else {
        int dir = ktarget < 160 ? -1 : 1;
        int y = GOAL_B - 20 - (int)(kdive * 20);
        rect(x - 14, y - 6, 28, 12, shirt);
        circle_fill(x + dir * 18, y, 6, C_SKIN);
        rect(dir > 0 ? x - 28 : x + 14, y - 3, 14, 6, C_BLACK);
        circle_fill(x + dir * 30, y - 6, 4, glove);
        circle_fill(x + dir * 28, y + 6, 4, glove);
    }
}

static void soccer_draw(void)
{
    int i, j;
    /* stands */
    rect(0, 0, SCR_W, 60, RGB(1, 1, 2));
    for (j = 0; j < 6; j++)
        for (i = 0; i < 40; i++) {
            static const uint8_t cc[] = { C_RED, C_WHITE, C_YELLOW, C_CYAN, C_PINK, C_ORANGE };
            int bounce = (phase == SHOW && last_goal && ((i + j + g_tick / 6) & 1)) ? 2 : 0;
            circle_fill(4 + i * 8 + (j & 1) * 4, 6 + j * 8 - bounce, 2, cc[(i * 7 + j * 3) % 6]);
        }
    /* pitch with stripes */
    for (j = 60; j < SCR_H; j += 20)
        rect(0, j, SCR_W, 20, ((j / 20) & 1) ? RGB(1, 5, 0) : RGB(1, 4, 0));
    /* goal net & frame */
    rect(GOAL_L, GOAL_T, GOAL_R - GOAL_L, GOAL_B - GOAL_T, RGB(0, 3, 0));
    for (i = GOAL_L; i < GOAL_R; i += 6) line(i, GOAL_T, i, GOAL_B, C_LGREY);
    for (j = GOAL_T; j < GOAL_B; j += 6) line(GOAL_L, j, GOAL_R, j, C_LGREY);
    rect(GOAL_L - 4, GOAL_T - 4, 4, GOAL_B - GOAL_T + 4, C_WHITE);
    rect(GOAL_R, GOAL_T - 4, 4, GOAL_B - GOAL_T + 4, C_WHITE);
    rect(GOAL_L - 4, GOAL_T - 4, GOAL_R - GOAL_L + 8, 4, C_WHITE);
    rect(0, GOAL_B, SCR_W, 2, C_WHITE);
    /* penalty spot */
    circle_fill(160, 205, 2, C_WHITE);

    draw_keeper();
    /* ball shadow + ball */
    ellipse_fill((int)bx, (int)(205 + (aim_y - 205) * flyt) + (int)br, (int)br, 2, RGB(0, 2, 0));
    circle_fill((int)bx, (int)by, (int)br, C_WHITE);
    circle((int)bx, (int)by, (int)br, C_BLACK);
    circle_fill((int)bx, (int)by, (int)(br / 3), C_BLACK);

    /* aiming reticle */
    if (phase == AIM_X || phase == AIM_Y) {
        uint8_t c = phase == AIM_X ? C_YELLOW : C_RED;
        if (phase == AIM_X) {
            line((int)aim_x, GOAL_T - 10, (int)aim_x, GOAL_B + 10, c);
        } else {
            line((int)aim_x, GOAL_T - 10, (int)aim_x, GOAL_B + 10, C_YELLOW);
            line((int)aim_x - 14, (int)aim_y, (int)aim_x + 14, (int)aim_y, c);
        }
        circle((int)aim_x, (int)aim_y, 6, c);
        panel(60, 214, 200, 22);
        text_center(222, phase == AIM_X ? "Z: LOCK LEFT / RIGHT" : "Z: LOCK HEIGHT", C_WHITE, 1);
    }

    if (phase == DEFEND) {
        circle((int)aim_x, (int)aim_y, 6, C_RED);
        circle((int)ktarget, GOAL_B - 8, 6, C_YELLOW);
        panel(12, 214, 296, 22);
        text_center(222, "LEFT/DOWN/RIGHT: PICK DIVE   Z: COMMIT", C_WHITE, 1);
    }
    /* scoreboard */
    {
        char score[64];
        snprintf(score, sizeof(score), "%s %d  YOU %d - %d CPU  %s",
                 shot >= SHOTS ? "SUDDEN DEATH" : "ROUND", shot + 1, goals, opponent,
                 defending ? "DEFEND" : "SHOOT");
        rect(0, 0, SCR_W, 19, RGB(0, 0, 1));
        text_center(6, score, C_WHITE, 1);
    }
    if (phase == SHOW && msg)
        text_center(80, msg, last_goal != defending ? C_YELLOW : C_RED, 3);
}

const Minigame GAME_SOCCER = {
    "PENALTY SHOOTOUT",
    "SHOOT: TAP Z TO LOCK AIM, THEN HEIGHT.\n"
    "DEFEND: WATCH THE RED TARGET. PICK A\n"
    "SIDE WITH LEFT/RIGHT OR DOWN FOR CENTER.\n"
    "TAP Z TO DIVE BEFORE THE KICK.\n\n"
    "FIVE ROUNDS. TIES GO TO SUDDEN DEATH.",
    soccer_start, soccer_update, soccer_draw
};
