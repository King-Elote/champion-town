/* Racket Club: top-down rally match against the club pro. First to 5.
 * The player can run forward to the net and volley the ball before it
 * bounces, which gives the pro less time to react. Stronger pros punish a
 * player camped at the net with lobs. */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include "game.h"

#define CL 60
#define CR 260
#define CT 16
#define CB 232
#define NET_Y 124
#define PY 212                  /* player baseline */
#define CPU_Y 36
#define HALF 16
#define WIN_PTS 5
#define PY_MIN (NET_Y + 14)     /* closest the player may stand to the net */
#define BOUNCE_NEAR (NET_Y + 50) /* where a normal shot bounces on your side */
#define BOUNCE_FAR (NET_Y - 50)
#define LOB_LAND (PY - 14)       /* a lob lands deep, behind a net rusher */

/* Everything that changes between difficulties lives in this table. */
static const struct {
    int swing;          /* frames the racket stays "hot" after Z */
    float reach;        /* extra racket reach in pixels */
    float cpu_speed;    /* pro's footspeed, px per frame */
    float cpu_err;      /* how badly the pro misjudges the ball */
    float max_speed;    /* top ball speed in a long rally */
    float serve;        /* serve speed */
    float aim;          /* 0 = pro hits back at random, 1 = always away from you */
    int lob;            /* % chance the pro lobs you when you are at the net */
    float pressure;     /* how much of your running range the pro attacks */
    float spread;       /* how far an edge hit angles the ball (big = riskier) */
} LV[4] = {
    /* EASY   */ { 14, 9, 1.45f, 1.70f, 3.3f, 1.5f, 0.00f, 0, 0.30f, 70 },
    /* MEDIUM */ { 10, 5, 2.00f, 1.00f, 4.0f, 1.8f, 0.40f, 20, 0.50f, 80 },
    /* HARD   */ {  8, 2, 2.60f, 0.60f, 4.8f, 2.2f, 0.75f, 40, 0.65f, 88 },
    /* PRO    */ {  6, 0, 3.20f, 0.35f, 5.6f, 2.6f, 1.00f, 65, 0.80f, 95 },
};

static float px, py, cx, bx, by, vx, vy, cpu_err, hit_y;
static int pscore, cscore, serve_timer, player_serves, rally;
static const char *msg, *flash;
static int swing, recovery, lob, bounced, flash_timer;

static void serve(void)
{
    py = PY;
    bx = player_serves ? px : cx;
    by = player_serves ? PY - 4 : CPU_Y + 4;
    hit_y = by;
    vx = vy = 0;
    /* -1 during a rally. The pro waits a second before serving. */
    serve_timer = player_serves ? 0 : TICK_HZ;
    rally = swing = recovery = lob = bounced = 0;
    cpu_err = 0;
}

static void tennis_start(void)
{
    px = cx = 160;
    pscore = cscore = 0;
    player_serves = 1;
    msg = "READY";
    flash = 0;
    flash_timer = 0;
    serve();
}

static int point(int player_won)
{
    if (player_won) { pscore++; msg = "YOUR POINT!"; audio_play(SND_POINT); audio_play(SND_CROWD); }
    else { cscore++; msg = "PRO'S POINT"; audio_play(SND_GROAN); }
    player_serves = player_won;
    flash_timer = 0;
    if (pscore >= WIN_PTS || cscore >= WIN_PTS) {
        snprintf(g_result, sizeof(g_result), "FINAL SCORE: YOU %d - %d PRO.", pscore, cscore);
        records_finish(SPORT_TENNIS, pscore, cscore, pscore > cscore);
        return pscore > cscore ? 1 : 2;
    }
    serve();
    return 0;
}

static void say(const char *s)
{
    flash = s;
    flash_timer = 45;
}

/* The pro's return: some randomness, blended with a shot aimed away from you. */
static void cpu_return(float speed)
{
    /* An unaimed return goes where the pro's racket face sends it. */
    float wild_x = 160 + (bx - cx) / HALF * 90 + rnd(-20, 20);
    float wild;
    float away = px < 160 ? CR - 28 : CL + 28;
    float a = LV[difficulty].aim;
    lob = py < NET_Y + 50 && rnd(0, 99) < LV[difficulty].lob;
    if (lob) {
        speed *= 0.72f;              /* slow and high: you have a chance to run back */
        away = px < 160 ? CR - 40 : CL + 40;
        a = 1;
        say("LOB!");
    }
    {
        /* Aim away from you, but never further than you could run in time:
         * stronger pros push that limit harder. */
        float target_y = lob ? LOB_LAND : py;
        float frames = (target_y - CPU_Y) / speed;
        float room = HALF + LV[difficulty].pressure * 3.2f * frames;
        float aimed;
        if (away > px + room) away = px + room;
        if (away < px - room) away = px - room;
        if (away < CL + 16) away = CL + 16;
        if (away > CR - 16) away = CR - 16;
        aimed = (away - bx) / frames;
        wild = (wild_x - bx) / frames;
        vx = wild * (1 - a) + aimed * a;
    }
    vy = speed;
}

static int tennis_update(void)
{
    float speed;
    if (flash_timer > 0 && --flash_timer == 0) flash = 0;
    if (key_held(K_LEFT)) px -= 3.2f;
    if (key_held(K_RIGHT)) px += 3.2f;
    if (px < CL + HALF) px = CL + HALF;
    if (px > CR - HALF) px = CR - HALF;

    if (serve_timer >= 0) {
        bx = player_serves ? px : cx;
        if (player_serves) {
            if (!key_pressed(K_A)) return 0;
        } else if (--serve_timer > 0) return 0;
        vy = player_serves ? -LV[difficulty].serve : LV[difficulty].serve;
        vx = (160.0f - bx) / (PY - CPU_Y) * fabsf(vy) + rnd(-4, 4) * 0.1f;
        hit_y = by;
        serve_timer = -1;
        msg = 0;
        audio_play(SND_RACKET);
        return 0;
    }
    msg = 0;

    /* Run toward the net (UP) or back to the baseline (DOWN). */
    if (key_held(K_UP)) py -= 2.6f;
    if (key_held(K_DOWN)) py += 2.6f;
    if (py < PY_MIN) py = PY_MIN;
    if (py > PY + 6) py = PY + 6;

    if (recovery > 0) recovery--;
    if (swing > 0) swing--;
    if (key_pressed(K_A) && recovery == 0) {
        swing = LV[difficulty].swing;
        recovery = 16;
        audio_play(SND_SWING);
    }

    /* CPU tracks the ball when it comes its way, otherwise drifts home */
    {
        float target = vy < 0 ? bx + cpu_err : 160;
        float cs = LV[difficulty].cpu_speed + 0.1f * cscore - 0.08f * pscore;
        if (cs < 1.2f) cs = 1.2f;
        if (cx < target - 2) cx += cs;
        else if (cx > target + 2) cx -= cs;
        if (cx < CL + HALF) cx = CL + HALF;
        if (cx > CR - HALF) cx = CR - HALF;
    }

    bx += vx; by += vy;
    /* The ball bounces once on the receiver's side. Landing wide loses the
     * point for the hitter; a ball that bounces in and gets past the
     * receiver wins it. vy > 0 means the pro hit it. */
    if (!bounced) {
        float land = vy > 0 ? (lob ? LOB_LAND : BOUNCE_NEAR) : BOUNCE_FAR;
        if ((vy > 0 && by >= land) || (vy < 0 && by <= land)) {
            if (bx < CL || bx > CR) return point(vy > 0);
            bounced = 1;
            audio_play(SND_BOUNCE);
        } else if (bx < CL - 10 || bx > CR + 10) return point(vy > 0);
    } else if (bx < CL - 10 || bx > CR + 10) return point(vy < 0);

    speed = fabsf(vy);
    if (swing > 0 && vy > 0 && by >= py - 4 && by <= py + 5 &&
        fabsf(bx - px) <= HALF + 3 + LV[difficulty].reach &&
        !(lob && !bounced)) {               /* a lob is over your head until it lands */
        int volley = !bounced;
        speed = speed * 1.04f + 0.03f + (volley ? 0.4f : 0);
        if (speed > LV[difficulty].max_speed + (volley ? 0.6f : 0))
            speed = LV[difficulty].max_speed + (volley ? 0.6f : 0);
        vy = -speed;
        {
            /* Where on the racket you hit decides where the ball lands:
             * the middle sends it back down the middle, the edges angle it
             * toward the sidelines, and the very tip can go wide. */
            float off = (bx - px) / HALF, frames = (py - 4 - CPU_Y) / speed;
            if (off > 1.25f) off = 1.25f;
            if (off < -1.25f) off = -1.25f;
            vx = (160 + off * LV[difficulty].spread * (volley ? 1.1f : 1) - bx) / frames;
        }
        by = py - 4;
        hit_y = by;
        bounced = lob = 0;
        swing = 0;
        audio_play(SND_RACKET);
        rally++;
        cpu_err = (float)rnd(-22, 22) * (0.5f + (rally < 20 ? rally : 20) * 0.05f) * LV[difficulty].cpu_err
                  * (volley ? 1.6f : 1);
        if (volley) say("VOLLEY!");
    } else if (vy < 0 && by <= CPU_Y + 4 && by >= CPU_Y - 5 && fabsf(bx - cx) <= HALF + 3) {
        speed = speed * 1.04f;
        if (speed > LV[difficulty].max_speed) speed = LV[difficulty].max_speed;
        by = CPU_Y + 4;
        hit_y = by;
        bounced = 0;
        cpu_return(speed);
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

/* Height of the ball above the court, for the shadow offset. */
static int ball_height(void)
{
    float land, t;
    if (serve_timer >= 0) return 4;
    land = vy > 0 ? (lob ? LOB_LAND : BOUNCE_NEAR) : BOUNCE_FAR;
    if (!bounced) {
        t = (by - hit_y) / (land - hit_y);
        if (t < 0) t = 0;
        if (t > 1) t = 1;
        return (int)(sinf(t * 3.14159f) * (lob ? 34 : 10)) + 1;
    }
    t = fabsf(by - land) / 40.0f;
    if (t > 1) t = 1;
    return (int)(sinf(t * 3.14159f) * 6);
}

/* ------------------------------------------------------------------ drawing
 * Three layers, like soccer.c: the court is the FPGA tile background; both
 * players, the reach marks, the swing, the ball and its shadow are FPGA
 * sprites; the scores and messages are the overlay. tennis_draw() (the ARM
 * path) draws the same layers in the same order. */
enum { OBJ_PRO = 1, OBJ_YOU, OBJ_SWING, OBJ_SHADOW, OBJ_BALL3, OBJ_BALL4, OBJ_REACH = 10 /* + level */ };

static void tennis_draw_bg(int v, int camx)
{
    (void)camx;
    int i;
    (void)v;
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
}

static int tennis_bg_variant(void) { return 0; }

static void tennis_draw_obj(int kind, int x, int y)
{
    if (kind == OBJ_PRO) draw_player(x, y, 1, C_WHITE);
    else if (kind == OBJ_YOU) draw_player(x, y, 0, C_YELLOW);
    else if (kind == OBJ_SWING) line(x - HALF, y, x + HALF, y - 4, C_WHITE);
    else if (kind == OBJ_SHADOW) ellipse_fill(x, y, 3, 2, RGB(0, 1, 1));
    else if (kind == OBJ_BALL3 || kind == OBJ_BALL4) circle_fill(x, y, kind == OBJ_BALL4 ? 4 : 3, RGB(6, 7, 0));
    else if (kind >= OBJ_REACH && kind < OBJ_REACH + 4) {
        int r = HALF + (int)LV[kind - OBJ_REACH].reach;
        pset(x - r, y, C_YELLOW);
        pset(x + r, y, C_YELLOW);
    }
}

#define ADD(k, ax, ay) do { if (n < max) { o[n].kind = (k); o[n].x = (ax); o[n].y = (ay); n++; } } while (0)

static int tennis_objects(SceneObj *o, int max)
{
    int n = 0, h;
    ADD(OBJ_PRO, (int)cx, CPU_Y - 8);
    ADD(OBJ_YOU, (int)px, (int)py + 8);
    /* reach guide: wider on easier levels */
    if (LV[difficulty].reach > 0) ADD(OBJ_REACH + difficulty, (int)px, (int)py - 8);
    if (swing > 0) ADD(OBJ_SWING, (int)px, (int)py);
    h = ball_height();
    ADD(OBJ_SHADOW, (int)bx + 2, (int)by + 2);
    ADD(h > 20 ? OBJ_BALL4 : OBJ_BALL3, (int)bx, (int)by - h);
    return n;
}

static void tennis_draw_overlay(void)
{
    char buf[48];
    snprintf(buf, sizeof(buf), "YOU %d", pscore);
    text_shadow(6, 200, buf, C_CYAN, 1);
    snprintf(buf, sizeof(buf), "PRO %d", cscore);
    text_shadow(6, 30, buf, C_PINK, 1);
    text_shadow(4, 110, levels[difficulty], C_YELLOW, 1);
    text(CR + 12, 110, "FIRST", C_WHITE, 1);
    text(CR + 12, 120, "TO 5", C_WHITE, 1);
    text(CR + 8, 190, "UP:", C_LGREY, 1);
    text(CR + 8, 200, "NET", C_LGREY, 1);
    if (flash && !msg) text_center(NET_Y - 30, flash, C_YELLOW, 2);
    if (msg) {
        panel(75, 93, 170, 34);
        text_center(99, msg, C_YELLOW, 1);
        text_center(113, player_serves ? "Z / SPACE TO SERVE" : "PRO SERVING", C_WHITE, 1);
    }
}

static unsigned tennis_overlay_key(void)
{
    unsigned k = 2166136261u;
#define MIX(v) (k = (k ^ (unsigned)(v)) * 16777619u)
    MIX(pscore); MIX(cscore); MIX(difficulty); MIX(player_serves);
    MIX((unsigned)(uintptr_t)flash); MIX((unsigned)(uintptr_t)msg);
#undef MIX
    return k;
}

static void tennis_draw(void)
{
    SceneObj o[SCENE_MAX_OBJS];
    int n = tennis_objects(o, SCENE_MAX_OBJS), i;
    tennis_draw_bg(0, 0);
    for (i = 0; i < n; i++) tennis_draw_obj(o[i].kind, o[i].x, o[i].y);
    tennis_draw_overlay();
}

static const Scene TENNIS_SCENE = {
    1, tennis_draw_bg, tennis_bg_variant, tennis_objects, tennis_draw_obj,
    tennis_draw_overlay, tennis_overlay_key
};

const Minigame GAME_TENNIS = {
    "RALLY MATCH",
    "LEFT / RIGHT MOVES. UP RUNS TO THE NET,\n"
    "DOWN BACKS OFF. TAP Z AS THE BALL COMES.\n"
    "HIT IT BEFORE IT BOUNCES FOR A VOLLEY:\n"
    "FASTER, SHARPER, HARDER TO RETURN. BUT\n"
    "WATCH FOR LOBS OVER YOUR HEAD.\n"
    "EDGE HITS ANGLE THE BALL. WIDE IS OUT.",
    tennis_start, tennis_update, tennis_draw,
    { "BIG RACKET, SLOW PRO, NO LOBS",
      "PRO AIMS SOMETIMES, LOBS NOW AND THEN",
      "SMALL RACKET, FAST PRO, AIMS AWAY",
      "TINY TIMING, PRO PUNISHES THE NET" },
    &TENNIS_SCENE
};
