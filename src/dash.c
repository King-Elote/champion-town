/* Sprint Arena: 100 m dash. Alternate LEFT and RIGHT to run. */
#include <stdio.h>
#include "game.h"

#define RUNNERS 4
#define PX_PER_M 30
#define LANE_TOP 116
#define LANE_H 28
#define PLAYER_LANE 2

static float pos[RUNNERS], spd[RUNNERS], top[RUNNERS], finish_t[RUNNERS];
static int last_key, count, race_t, done_t, stumble;
static const Outfit looks[RUNNERS] = {
    { RGB(0, 5, 0), RGB(0, 3, 0), RGB(0, 2, 0), RGB(0, 0, 0), RGB(5, 3, 1), C_BLACK },
    { RGB(7, 0, 0), RGB(5, 0, 0), RGB(3, 0, 0), RGB(6, 5, 1), RGB(7, 6, 3), C_BLACK },
    { RGB(0, 2, 3), RGB(7, 1, 0), RGB(4, 0, 0), RGB(2, 1, 0), C_SKIN, C_WHITE },
    { RGB(7, 6, 0), RGB(5, 0, 2), RGB(3, 0, 1), RGB(1, 0, 0), RGB(4, 2, 1), C_BLACK },
};

static void dash_start(void)
{
    int i;
    for (i = 0; i < RUNNERS; i++) {
        pos[i] = 0; spd[i] = 0; finish_t[i] = 0;
        top[i] = 6.4f + difficulty * 0.8f + i * 0.35f + rnd(0, 30) / 100.0f;   /* m/s */
    }
    last_key = -1;
    count = 180;
    race_t = 0; done_t = 0; stumble = 0;
}

static int place_of(int r)
{
    int i, p = 1;
    for (i = 0; i < RUNNERS; i++)
        if (i != r && finish_t[i] > 0 && finish_t[i] < finish_t[r]) p++;
    return p;
}

static int dash_update(void)
{
    int i;
    if (count > 0) {
        if (--count == 0) audio_play(SND_START);
        return 0;
    }
    race_t++;
    /* player input */
    if (finish_t[PLAYER_LANE] == 0) {
        int k = key_pressed(K_LEFT) ? 0 : key_pressed(K_RIGHT) ? 1 : -1;
        if (k >= 0) {
            if (k != last_key) spd[PLAYER_LANE] += 1.0f;
            else { spd[PLAYER_LANE] *= 0.75f; stumble = 20; }
            last_key = k;
        }
        if (spd[PLAYER_LANE] > 12) spd[PLAYER_LANE] = 12;
        spd[PLAYER_LANE] *= 0.985f;
    }
    for (i = 0; i < RUNNERS; i++) {
        if (i != PLAYER_LANE) {
            float target = top[i] + ((race_t / 20 + i) % 3 - 1) * 0.25f;
            spd[i] += (target - spd[i]) * 0.03f;
        }
        if (finish_t[i] == 0) {
            pos[i] += spd[i] / TICK_HZ;
            if (pos[i] >= 100) finish_t[i] = race_t / (float)TICK_HZ;
        } else {
            spd[i] *= 0.95f;
            pos[i] += spd[i] / TICK_HZ;
        }
    }
    if (stumble) stumble--;
    if (finish_t[PLAYER_LANE] > 0) {
        if (++done_t > 150) {
            int p = place_of(PLAYER_LANE);
            static const char *const nth[] = { "", "1ST", "2ND", "3RD", "4TH" };
            snprintf(g_result, sizeof(g_result), "YOU FINISHED %s IN %.2f SECONDS.", nth[p],
                     finish_t[PLAYER_LANE]);
            records_finish(SPORT_DASH, (int)(finish_t[PLAYER_LANE] * TICK_HZ + 0.5f), 0, p == 1);
            return p == 1 ? 1 : 2;
        }
    }
    if (race_t > 60 * 40) {   /* gave up running */
        snprintf(g_result, sizeof(g_result), "THE RACE ENDED WITHOUT YOU FINISHING.");
        return 2;
    }
    return 0;
}

static void dash_draw(void)
{
    int i, m, cam = (int)(pos[PLAYER_LANE] * PX_PER_M) - 90;
    char buf[48];
    /* sky, stands and crowd */
    rect(0, 0, SCR_W, 40, RGB(3, 5, 3));
    rect(0, 40, SCR_W, 60, RGB(2, 2, 2));
    for (i = 0; i < 60; i++) {
        static const uint8_t cc[] = { C_RED, C_WHITE, C_YELLOW, C_CYAN, C_PINK, C_ORANGE };
        int x = ((i * 23 - cam / 3) % 340 + 340) % 340 - 10;
        int hop = (count == 0 && ((i + g_tick / 5) & 3) == 0) ? 2 : 0;
        circle_fill(x, 50 + (i % 4) * 12 - hop, 3, cc[i % 6]);
    }
    rect(0, 100, SCR_W, 16, RGB(1, 3, 0));
    /* lanes */
    rect(0, LANE_TOP, SCR_W, LANE_H * RUNNERS, RGB(5, 1, 0));
    for (i = 0; i <= RUNNERS; i++) rect(0, LANE_TOP + i * LANE_H, SCR_W, 1, C_WHITE);
    rect(0, LANE_TOP + LANE_H * RUNNERS + 1, SCR_W, SCR_H, RGB(1, 3, 0));
    /* distance markers */
    for (m = 0; m <= 100; m += 10) {
        int x = m * PX_PER_M - cam;
        if (x < -40 || x > SCR_W + 40) continue;
        if (m == 100) {
            int r, c;
            for (r = 0; r < (LANE_H * RUNNERS) / 4; r++)
                for (c = 0; c < 2; c++)
                    rect(x + c * 4, LANE_TOP + r * 4, 4, 4, ((r + c) & 1) ? C_BLACK : C_WHITE);
            text_shadow(x - 14, 104, "FINISH", C_YELLOW, 1);
        } else {
            rect(x, LANE_TOP, 2, LANE_H * RUNNERS, C_LGREY);
            snprintf(buf, sizeof(buf), "%dM", m);
            text_shadow(x - 6, 104, buf, C_WHITE, 1);
        }
    }
    /* runners */
    for (i = 0; i < RUNNERS; i++) {
        int x = (int)(pos[i] * PX_PER_M) - cam - 12;
        int y = LANE_TOP + i * LANE_H - 8;
        int frame = (count == 0 && spd[i] > 0.5f) ? 1 + ((int)(pos[i] * 1.6f) & 1) : 0;
        if (x < -30 || x > SCR_W + 10) continue;
        draw_person(x, y, DIR_RIGHT, frame == 2 ? 0 : frame, 2, &looks[i]);
        if (i == PLAYER_LANE) {
            int ax = x + 12, ay = y - 6;
            rect(ax - 3, ay - 2, 7, 2, C_YELLOW);
            rect(ax - 1, ay, 3, 2, C_YELLOW);
        }
    }
    /* HUD */
    rect(0, 0, SCR_W, 18, RGB(0, 0, 1));
    snprintf(buf, sizeof(buf), "%.1f M", pos[PLAYER_LANE] > 100 ? 100.0f : pos[PLAYER_LANE]);
    text(6, 6, buf, C_WHITE, 1);
    snprintf(buf, sizeof(buf), "TIME %.2f", race_t / (float)TICK_HZ);
    text(120, 6, buf, C_WHITE, 1);
    rect(230, 5, 84, 8, C_DGREY);
    rect(230, 5, (int)(spd[PLAYER_LANE] * 7), 8, spd[PLAYER_LANE] > 9 ? C_GREEN : C_YELLOW);
    if (count > 0) {
        const char *c = count > 120 ? "3" : count > 60 ? "2" : "1";
        text_center(150, c, C_YELLOW, 5);
        if (count > 150) text_center(200, "ALTERNATE LEFT / RIGHT!", C_WHITE, 1);
    } else if (race_t < 40) {
        text_center(150, "GO!", C_GREEN, 5);
    }
    if (stumble) text_center(30, "STUMBLE! ALTERNATE KEYS!", C_RED, 1);
    if (finish_t[PLAYER_LANE] > 0) {
        int p = place_of(PLAYER_LANE);
        static const char *const nth[] = { "", "1ST PLACE!", "2ND PLACE", "3RD PLACE", "4TH PLACE" };
        text_center(150, nth[p], p == 1 ? C_YELLOW : C_WHITE, 3);
    }
}

const Minigame GAME_DASH = {
    "100 METER DASH",
    "WHEN THE COUNTDOWN ENDS, PRESS LEFT AND\n"
    "RIGHT ONE AFTER THE OTHER, AS FAST AS\n"
    "YOU CAN. PRESSING THE SAME KEY TWICE\n"
    "MAKES YOU STUMBLE AND SLOW DOWN.\n\n"
    "FINISH IN FIRST PLACE TO WIN.",
    dash_start, dash_update, dash_draw
};
