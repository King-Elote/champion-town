/* Racket Club: top-down rally match against the club pro. First to 5. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include "game.h"

#define CL 60
#define CR 260
#define CT 16
#define CB 232
#define NET_Y 124
#define PY 212
#define CPU_Y 36
#define HALF 16
#define WIN_PTS 5

static float px, cx, bx, by, vx, vy, cpu_err;
static int pscore, cscore, serve_timer, player_serves, rally;
static const char *msg;
static int swing, recovery;

static void serve(void)
{
    bx = player_serves ? px : cx;
    by = player_serves ? PY - 4 : CPU_Y + 4;
    vx = vy = 0;
    /* -1 during a rally. The pro waits a second before serving. */
    serve_timer = player_serves ? 0 : TICK_HZ;
    rally = swing = recovery = 0;
    cpu_err = 0;
}

static void tennis_start(void)
{
    px = cx = 160;
    pscore = cscore = 0;
    player_serves = 1;
    msg = "READY";
    serve();
}

static int point(int player_won)
{
    if (player_won) { pscore++; msg = "YOUR POINT!"; }
    else { cscore++; msg = "PRO'S POINT"; }
    player_serves = player_won;
    if (pscore >= WIN_PTS || cscore >= WIN_PTS) {
        snprintf(g_result, sizeof(g_result), "FINAL SCORE: YOU %d - %d PRO.", pscore, cscore);
        records_finish(SPORT_TENNIS, pscore, cscore, pscore > cscore);
        return pscore > cscore ? 1 : 2;
    }
    serve();
    return 0;
}

static int tennis_update(void)
{
    float speed;
    if (key_held(K_LEFT)) px -= 3.2f;
    if (key_held(K_RIGHT)) px += 3.2f;
    if (px < CL + HALF) px = CL + HALF;
    if (px > CR - HALF) px = CR - HALF;

    if (serve_timer >= 0) {
        bx = player_serves ? px : cx;
        if (player_serves) {
            if (!key_pressed(K_A)) return 0;
        } else if (--serve_timer > 0) return 0;
        vy = player_serves ? -1.8f : 1.8f;
        vx = (160.0f - bx) / (PY - CPU_Y) * 1.8f + rnd(-4, 4) * 0.1f;
        serve_timer = -1;
        msg = 0;
        audio_play(SND_RACKET);
        return 0;
    }
    msg = 0;
    if (recovery > 0) recovery--;
    if (swing > 0) swing--;
    if (key_pressed(K_A) && recovery == 0) {
        swing = 10 - difficulty * 2;
        recovery = 16;
    }

    /* CPU tracks the ball when it comes its way, otherwise drifts home */
    {
        float target = vy < 0 ? bx + cpu_err : 160;
        float cs = 1.8f + difficulty * 0.5f + 0.15f * cscore - 0.1f * pscore;
        if (cs < 1.4f) cs = 1.4f;
        if (cx < target - 2) cx += cs;
        else if (cx > target + 2) cx -= cs;
        if (cx < CL + HALF) cx = CL + HALF;
        if (cx > CR - HALF) cx = CR - HALF;
    }

    bx += vx; by += vy;
    /* A wide shot loses the point for its hitter. */
    if (bx < CL || bx > CR) return point(vy > 0);

    speed = fabsf(vy);
    if (swing > 0 && vy > 0 && by >= PY - 3 && by <= PY + 4 && fabsf(bx - px) <= HALF + 3) {
        speed = speed * 1.04f + 0.03f;
        if (speed > 4.5f) speed = 4.5f;
        vy = -speed;
        vx = (bx - px) / HALF * 2.5f;
        by = PY - 4;
        audio_play(SND_RACKET);
        rally++;
        cpu_err = (float)rnd(-22, 22) * (0.5f + rally * 0.05f);
    } else if (vy < 0 && by <= CPU_Y + 3 && by >= CPU_Y - 4 && fabsf(bx - cx) <= HALF + 3) {
        speed = speed * 1.04f;
        if (speed > 4.5f) speed = 4.5f;
        vy = speed;
        vx = (bx - cx) / HALF * 2.25f + (float)rnd(-8, 8) / 10.0f;
        by = CPU_Y + 4;
        audio_play(SND_RACKET);
        rally++;
    }
    if (by > CB) return point(0);
    if (by < CT) return point(1);
    return 0;
}

static void draw_player(int x, int y, int top, uint8_t shirt)
{
    /* body seen from above, with racket */
    circle_fill(x, y, 6, shirt);
    circle_fill(x, y, 3, top ? RGB(1, 1, 0) : RGB(3, 1, 0));
    rect(x - HALF, top ? y + 7 : y - 9, HALF * 2, 3, C_DGREY);
    rect(x - HALF + 2, top ? y + 7 : y - 9, HALF * 2 - 4, 3, top ? C_RED : C_ORANGE);
}

static void tennis_draw(void)
{
    char buf[48];
    int i, shadow;
    rect(0, 0, SCR_W, SCR_H, RGB(1, 3, 1));
    rect(CL - 10, CT - 10, CR - CL + 20, CB - CT + 20, RGB(5, 2, 1));
    rect(CL, CT, CR - CL, CB - CT, RGB(0, 4, 1));
    frame_rect(CL, CT, CR - CL, CB - CT, C_WHITE);
    rect(CL + 22, CT, 1, CB - CT, C_WHITE);
    rect(CR - 23, CT, 1, CB - CT, C_WHITE);
    rect(CL + 22, NET_Y - 54, CR - CL - 44, 1, C_WHITE);
    rect(CL + 22, NET_Y + 54, CR - CL - 44, 1, C_WHITE);
    rect(160, NET_Y - 54, 1, 108, C_WHITE);
    /* net */
    rect(CL - 8, NET_Y - 2, CR - CL + 16, 4, C_LGREY);
    for (i = CL - 8; i < CR + 8; i += 4) pset(i, NET_Y, C_DGREY);
    rect(CL - 10, NET_Y - 3, 3, 6, C_DGREY);
    rect(CR + 7, NET_Y - 3, 3, 6, C_DGREY);

    draw_player((int)cx, CPU_Y - 8, 1, C_WHITE);
    draw_player((int)px, PY + 8, 0, C_YELLOW);

    if (swing > 0) line((int)px - HALF, PY, (int)px + HALF, PY - 4, C_WHITE);

    /* ball with a little hop: height peaks mid-flight between rackets */
    {
        float t = (by - CPU_Y) / (float)(PY - CPU_Y);
        if (t < 0) t = 0;
        if (t > 1) t = 1;
        shadow = (int)(sinf(t * 3.14159f) * 10);
    }
    ellipse_fill((int)bx + 2, (int)by + 2, 3, 2, RGB(0, 1, 1));
    circle_fill((int)bx, (int)by - shadow, 3, RGB(6, 7, 0));

    snprintf(buf, sizeof(buf), "YOU %d", pscore);
    text_shadow(6, 200, buf, C_CYAN, 1);
    snprintf(buf, sizeof(buf), "PRO %d", cscore);
    text_shadow(6, 30, buf, C_PINK, 1);
    text(CR + 12, 110, "FIRST", C_WHITE, 1);
    text(CR + 12, 120, "TO 5", C_WHITE, 1);
    if (msg) {
        panel(75, 93, 170, 34);
        text_center(99, msg, C_YELLOW, 1);
        text_center(113, player_serves ? "Z / SPACE TO SERVE" : "PRO SERVING", C_WHITE, 1);
    }
}

const Minigame GAME_TENNIS = {
    "RALLY MATCH",
    "MOVE YOUR RACKET WITH LEFT / RIGHT.\n"
    "TAP Z OR SPACE AS THE BALL REACHES YOU.\n"
    "EDGE HITS ANGLE THE BALL. WIDE IS OUT.\n"
    "YOU SERVE FIRST. WINNER SERVES NEXT.\n\n"
    "FIRST TO 5 POINTS WINS.",
    tennis_start, tennis_update, tennis_draw
};
