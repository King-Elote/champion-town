/* Kickoff Stadium: penalty shootout.
 * Shooting: wait for the referee's whistle, then lock aim left/right and
 * height before the shot clock runs out.
 * Defending: after the whistle the CPU runs up and shoots. Dive LEFT or
 * RIGHT (or jump UP for a high central shot) to reach the ball. */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include "game.h"

#define GOAL_L 70
#define GOAL_R 250
#define GOAL_T 50
#define GOAL_B 130
#define SHOTS 5
#ifndef DIVE_FRAMES
#define DIVE_FRAMES 20
#endif
#define DIVE_DIST 58
#ifndef COVER
#define COVER 44
#define LATE 0.65f
#endif

enum { WAIT, AIM_X, AIM_Y, RUNUP, FLY, SHOW };
enum { STAND, DIVE_L, DIVE_R, JUMP };

static const struct {
    float aim_speed;   /* how fast your aim marker sweeps */
    int shot_clock;    /* frames to finish aiming after the whistle (0 = none) */
    int early;         /* shooting before the whistle: 0 ignored, 1 retake, 2 shot lost */
    int guess;         /* % the CPU keeper reads your side */
    int react;         /* frames before the CPU keeper starts its dive */
    float keeper;      /* CPU keeper reach multiplier */
    int runup;         /* CPU run-up frames after the whistle */
    int fly;           /* CPU shot flight frames */
    int show;          /* where the CPU aims: 2 from the whistle, 1 at the kick, 0 never */
    int adapt;         /* % the CPU switches sides if you dive before the kick */
    int corner;        /* % the CPU shoots for the corners */
    int wide;          /* how close to the post a CPU corner shot goes */
    float you;         /* your keeper's reach multiplier */
} LV[4] = {
    /* EASY   */ { 0.032f,   0, 0, 15, 12, 0.75f, 70, 46, 2,  0, 40, 60, 1.15f },
    /* MEDIUM */ { 0.045f, 480, 1, 35,  7, 0.90f, 55, 34, 1, 25, 60, 64, 1.00f },
    /* HARD   */ { 0.060f, 300, 2, 55,  3, 1.05f, 45, 32, 0, 55, 80, 68, 0.88f },
    /* PRO    */ { 0.075f, 210, 2, 70,  0, 1.15f, 38, 29, 0, 85, 95, 72, 0.78f },
};

static int phase, shot, goals, timer, opponent, defending, last_goal, clock_left;
static int dive, dive_at, whistle_flash, post, early_dive;
static float aim_x, aim_y, t_aim, bx, by, br, kx, kdive, flyt, fly_step, kick_y;
static const char *msg, *note;

static void reset_shot(void)
{
    phase = WAIT;
    timer = rnd(55, 95);
    t_aim = (float)rnd(0, 628) / 100.0f;
    aim_x = 160; aim_y = 90;
    bx = 160; by = 205; br = 8; kick_y = 205;
    kx = 160; kdive = 0; dive = STAND; dive_at = 0; early_dive = 0;
    flyt = 0; post = 0; clock_left = 0;
    note = 0;
    if (defending) {
        int corner = rnd(0, 99) < LV[difficulty].corner;
        int side = rnd(0, 2) - 1;
        if (corner && side == 0) side = rnd(0, 1) ? 1 : -1;
        aim_x = 160 + side * (corner ? rnd(50, LV[difficulty].wide) : rnd(30, 44));
        if (side == 0) aim_x = 160 + rnd(-10, 10);
        aim_y = corner ? rnd(60, 82) : rnd(84, 116);
    }
    msg = 0;
}

static void soccer_start(void)
{
    shot = goals = opponent = defending = last_goal = 0;
    whistle_flash = 0;
    reset_shot();
}

static void blow_whistle(void)
{
    audio_play(SND_WHISTLE);
    whistle_flash = 40;
}

static void start_dive(int d)
{
    if (dive != STAND) return;
    dive = d;
    dive_at = 0;
    audio_play(SND_DIVE);
}

static void kick(float frames)
{
    audio_play(SND_KICK);
    phase = FLY;
    flyt = 0;
    fly_step = 1.0f / frames;
}

/* Keeper position along the goal line as the dive plays out. */
static void keeper_move(void)
{
    if (dive == STAND) { kdive = 0; kx = 160; return; }
    if (dive_at < DIVE_FRAMES) dive_at++;
    kdive = (float)dive_at / DIVE_FRAMES;
    kdive = kdive * (2 - kdive);                         /* ease out */
    kx = 160 + (dive == DIVE_L ? -1 : dive == DIVE_R ? 1 : 0) * DIVE_DIST * kdive;
}

static int saved(float reach)
{
    if (dive == STAND) return fabsf(aim_x - 160) < 22 * reach && aim_y > 72;
    if (dive == JUMP) return fabsf(aim_x - 160) < 26 * reach && kdive > 0.5f;
    {
        int dir = dive == DIVE_L ? -1 : 1;
        float hands = kx + dir * 22 * kdive;
        float d = (aim_x - hands) * dir;            /* >0: past the gloves */
        if (kdive < LATE) return 0;                 /* dived too late */
        if (aim_y < 64 && kdive < 0.95f) return 0;  /* top corner needs a full stretch */
        return d < 10 * reach && d > -COVER * reach;
    }
}

static void cpu_keeper(void)
{
    /* The CPU keeper picks a side at the kick and goes after a short delay. */
    int z = aim_x < 130 ? -1 : aim_x > 190 ? 1 : 0;
    int guess = rnd(0, 99) < LV[difficulty].guess ? z : rnd(-1, 1);
    dive_at = -LV[difficulty].react;
    dive = guess < 0 ? DIVE_L : guess > 0 ? DIVE_R : (aim_y < 72 ? JUMP : STAND);
    if (dive != STAND) audio_play(SND_DIVE);
}

static void finish_shot(void)
{
    int in = aim_x > GOAL_L + 4 && aim_x < GOAL_R - 4 && aim_y > GOAL_T + 4;
    int stopped = in && saved(defending ? LV[difficulty].you : LV[difficulty].keeper);
    post = !in && aim_y > GOAL_T - 6 &&
           (fabsf(aim_x - GOAL_L) < 9 || fabsf(aim_x - GOAL_R) < 9 ||
            (aim_x > GOAL_L && aim_x < GOAL_R && aim_y < GOAL_T + 5));
    last_goal = in && !stopped;
    if (post) audio_play(SND_POST);
    if (stopped) audio_play(SND_CATCH);
    if (defending) {
        opponent += last_goal;
        msg = last_goal ? "THEY SCORE!" : stopped ? "YOUR SAVE!" : post ? "OFF THE POST!" : "THEY MISSED!";
        audio_play(last_goal ? SND_GROAN : SND_CROWD);
    } else {
        goals += last_goal;
        msg = last_goal ? "GOAL!" : stopped ? "SAVED!" : post ? "OFF THE POST!" : "MISSED!";
        audio_play(last_goal ? SND_CROWD : SND_GROAN);
    }
    phase = SHOW; timer = 90;
}

static int soccer_update(void)
{
    float spd = LV[difficulty].aim_speed + (shot < SHOTS ? shot : SHOTS) * 0.004f;
    if (whistle_flash > 0) whistle_flash--;
    switch (phase) {
    case WAIT:
        if (!defending && confirm_pressed() && LV[difficulty].early) {
            audio_play(SND_FOUL);
            if (LV[difficulty].early == 2) {
                aim_x = 160; aim_y = 300;               /* wasted kick */
                msg = "TOO EARLY!";
                note = "KICK LOST: WAIT FOR THE WHISTLE";
                last_goal = 0;
                audio_play(SND_GROAN);
                phase = SHOW; timer = 100;
                return 0;
            }
            note = "TOO EARLY! WAIT FOR THE WHISTLE";
            timer = rnd(60, 100);
        }
        if (--timer <= 0) {
            blow_whistle();
            note = 0;
            if (defending) { phase = RUNUP; timer = LV[difficulty].runup; }
            else { phase = AIM_X; clock_left = LV[difficulty].shot_clock; }
        }
        break;
    case AIM_X:
    case AIM_Y:
        if (clock_left > 0 && --clock_left == 0) {
            audio_play(SND_FOUL);
            msg = "TOO SLOW!";
            note = "SHOOT BEFORE THE CLOCK RUNS OUT";
            aim_y = 300;
            last_goal = 0;
            audio_play(SND_GROAN);
            phase = SHOW; timer = 100;
            break;
        }
        if (phase == AIM_X) {
            t_aim += spd;
            aim_x = 160 + sinf(t_aim) * 112;
            if (confirm_pressed()) { phase = AIM_Y; t_aim = 0; audio_play(SND_SELECT); }
        } else {
            t_aim += spd * 1.2f;
            aim_y = 90 - sinf(t_aim) * 58;            /* 32 .. 148, top first */
            if (aim_y > GOAL_B - 6) aim_y = GOAL_B - 6;
            if (confirm_pressed()) {
                cpu_keeper();
                kick(32);
            }
        }
        break;
    case RUNUP:
        /* The shooter runs in. Diving now is a gamble: a smart shooter
         * sees it and switches sides. */
        if (key_pressed(K_LEFT)) { start_dive(DIVE_L); early_dive = 1; }
        if (key_pressed(K_RIGHT)) { start_dive(DIVE_R); early_dive = 1; }
        if (key_pressed(K_UP)) { start_dive(JUMP); early_dive = 1; }
        keeper_move();
        if (--timer <= 0) {
            if (early_dive && dive != JUMP && rnd(0, 99) < LV[difficulty].adapt) {
                aim_x = 160 + (dive == DIVE_L ? 1 : -1) * rnd(40, 62);
                note = "THE SHOOTER READ YOUR DIVE!";
            }
            kick(LV[difficulty].fly);
        }
        break;
    case FLY:
        if (defending) {
            if (key_pressed(K_LEFT)) start_dive(DIVE_L);
            if (key_pressed(K_RIGHT)) start_dive(DIVE_R);
            if (key_pressed(K_UP)) start_dive(JUMP);
            keeper_move();
        } else if (dive_at < 0) dive_at++;
        else if (dive != STAND) keeper_move();
        flyt += fly_step;
        if (flyt > 1) flyt = 1;
        bx = 160 + (aim_x - 160) * flyt;
        by = kick_y + (aim_y - kick_y) * flyt - sinf(flyt * 3.14159f) * 22;
        br = 8 - 4 * flyt;
        if (flyt >= 1) finish_shot();
        break;
    case SHOW:
        if (--timer <= 0 || (timer < 70 && confirm_pressed())) {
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

/* ------------------------------------------------------------------ drawing
 * The picture is split into three layers so the FPGA engine can draw it:
 *   background : stands, pitch, goal (static; 6 variants for cheering
 *                stands and the flashing post) -> FPGA tiles
 *   objects    : referee, keeper, ball, shooter, aim marks, each drawn at
 *                an anchor point and only ever moved -> FPGA sprites
 *   overlay    : scoreboard, panels and text -> FB overlay, re-sent only
 *                when its text changes
 * soccer_draw() (the ARM / CPU-only path) draws the same three layers in
 * the same order, so both renderers make the identical frame. */
enum {
    OBJ_REF = 1,
    OBJ_KEEPER = 10,        /* + pose * 2 + defending (pose 0 stand, 1 jump, 2 dive L, 3 dive R) */
    OBJ_SHADOW = 30,        /* + radius */
    OBJ_BALL = 40,          /* + radius * 4 + inner radius */
    OBJ_SHOOTER = 80,       /* + frame * 2 + defending */
    OBJ_VLINE = 90,         /* + 0 yellow, 1 red */
    OBJ_HLINE = 92,
    OBJ_RING = 94,
};

static void soccer_draw_bg(int v, int camx)
{
    (void)camx;
    int i, j;
    int cheer = v % 3, postflash = v / 3;
    /* stands */
    rect(0, 0, SCR_W, 60, RGB(1, 1, 2));
    for (j = 0; j < 6; j++)
        for (i = 0; i < 40; i++) {
            static const uint8_t cc[] = { C_RED, C_WHITE, C_YELLOW, C_CYAN, C_PINK, C_ORANGE };
            int bounce = (cheer && ((i + j + (cheer - 1)) & 1)) ? 2 : 0;
            circle_fill(4 + i * 8 + (j & 1) * 4, 6 + j * 8 - bounce, 2, cc[(i * 7 + j * 3) % 6]);
        }
    /* pitch with stripes */
    for (j = 60; j < SCR_H; j += 20)
        rect(0, j, SCR_W, 20, ((j / 20) & 1) ? RGB(1, 5, 0) : RGB(1, 4, 0));
    /* goal net & frame */
    rect(GOAL_L, GOAL_T, GOAL_R - GOAL_L, GOAL_B - GOAL_T, RGB(0, 3, 0));
    for (i = GOAL_L; i < GOAL_R; i += 6) line(i, GOAL_T, i, GOAL_B, C_LGREY);
    for (j = GOAL_T; j < GOAL_B; j += 6) line(GOAL_L, j, GOAL_R, j, C_LGREY);
    {
        uint8_t pc = postflash ? C_YELLOW : C_WHITE;
        rect(GOAL_L - 4, GOAL_T - 4, 4, GOAL_B - GOAL_T + 4, pc);
        rect(GOAL_R, GOAL_T - 4, 4, GOAL_B - GOAL_T + 4, pc);
        rect(GOAL_L - 4, GOAL_T - 4, GOAL_R - GOAL_L + 8, 4, pc);
    }
    rect(0, GOAL_B, SCR_W, 2, C_WHITE);
    /* penalty spot */
    circle_fill(160, 205, 2, C_WHITE);
}

static int soccer_bg_variant(void)
{
    int cheer = phase == SHOW && last_goal != defending;
    int v = cheer ? 1 + (int)((g_tick / 6) & 1) : 0;
    if (phase == SHOW && post && (g_tick & 4)) v += 3;
    return v;
}

static const Outfit REF_OUTFIT = { C_BLACK, C_BLACK, C_DGREY, RGB(1, 0, 0), C_SKIN, C_BLACK };
static const Outfit YOU_OUTFIT = { RGB(0, 2, 3), RGB(7, 1, 0), RGB(4, 0, 0), RGB(2, 1, 0), C_SKIN, C_WHITE };
static const Outfit CPU_OUTFIT = { C_RED, C_WHITE, C_LGREY, RGB(1, 0, 0), RGB(5, 3, 1), C_BLACK };

/* Draw one object with its anchor at (x, y). */
static void soccer_draw_obj(int kind, int x, int y)
{
    if (kind == OBJ_REF) { draw_person(x, y, DIR_RIGHT, 0, 2, &REF_OUTFIT); return; }
    if (kind >= OBJ_KEEPER && kind < OBJ_KEEPER + 8) {
        int pose = (kind - OBJ_KEEPER) / 2, def = (kind - OBJ_KEEPER) & 1;
        const uint8_t shirt = def ? C_YELLOW : C_PURPLE, glove = def ? C_GREEN : C_YELLOW;
        if (pose == 1) {                         /* jump, anchor (x, feet) */
            rect(x - 8, y - 30, 16, 18, shirt);
            rect(x - 7, y - 12, 5, 12, C_BLACK);
            rect(x + 2, y - 12, 5, 12, C_BLACK);
            circle_fill(x, y - 36, 6, C_SKIN);
            line(x - 6, y - 30, x - 10, y - 50, shirt);
            line(x + 6, y - 30, x + 10, y - 50, shirt);
            circle_fill(x - 10, y - 52, 3, glove);
            circle_fill(x + 10, y - 52, 3, glove);
        } else if (pose == 0) {                  /* stand, anchor (x, goal line) */
            rect(x - 8, y - 30, 16, 18, shirt);
            rect(x - 7, y - 12, 5, 12, C_BLACK);
            rect(x + 2, y - 12, 5, 12, C_BLACK);
            circle_fill(x, y - 36, 6, C_SKIN);
            line(x - 8, y - 28, x - 16, y - 40, shirt);
            line(x + 8, y - 28, x + 16, y - 40, shirt);
            circle_fill(x - 16, y - 41, 3, glove);
            circle_fill(x + 16, y - 41, 3, glove);
        } else {                                 /* dive, anchor (x, body centre) */
            int dir = pose == 2 ? -1 : 1;
            rect(x - 14, y - 6, 28, 12, shirt);
            circle_fill(x + dir * 18, y, 6, C_SKIN);
            rect(dir > 0 ? x - 28 : x + 14, y - 3, 14, 6, C_BLACK);
            circle_fill(x + dir * 30, y - 6, 4, glove);
            circle_fill(x + dir * 28, y + 6, 4, glove);
        }
        return;
    }
    if (kind >= OBJ_SHADOW && kind < OBJ_SHADOW + 10) {
        ellipse_fill(x, y, kind - OBJ_SHADOW, 2, RGB(0, 2, 0));
        return;
    }
    if (kind >= OBJ_BALL && kind < OBJ_BALL + 40) {
        int r = (kind - OBJ_BALL) / 4, inner = (kind - OBJ_BALL) % 4;
        circle_fill(x, y, r, C_WHITE);
        circle(x, y, r, C_BLACK);
        circle_fill(x, y, inner, C_BLACK);
        return;
    }
    if (kind >= OBJ_SHOOTER && kind < OBJ_SHOOTER + 6) {
        int frame = (kind - OBJ_SHOOTER) / 2, def = (kind - OBJ_SHOOTER) & 1;
        draw_person(x, y, DIR_RIGHT, frame, 2, def ? &CPU_OUTFIT : &YOU_OUTFIT);
        return;
    }
    {
        uint8_t c = (kind & 1) ? C_RED : C_YELLOW;
        if (kind / 2 == OBJ_VLINE / 2) line(x, y, x, y + (GOAL_B - GOAL_T) + 20, c);
        else if (kind / 2 == OBJ_HLINE / 2) line(x, y, x + 28, y, c);
        else if (kind / 2 == OBJ_RING / 2) circle(x, y, 6, c);
    }
}

#define ADD(k, ax, ay) do { if (n < max) { o[n].kind = (k); o[n].x = (ax); o[n].y = (ay); n++; } } while (0)

/* Every moving thing in the frame, back to front. */
static int soccer_objects(SceneObj *o, int max)
{
    int n = 0;
    int show_target = defending && (LV[difficulty].show == 2 ? phase != WAIT
                      : LV[difficulty].show == 1 ? (phase == FLY || phase == SHOW) : phase == SHOW);
    ADD(OBJ_REF, 22, 150);
    {   /* keeper */
        int x = (int)kx;
        if (dive == JUMP && kdive > 0.1f) ADD(OBJ_KEEPER + 2 + defending, x, GOAL_B - (int)(kdive * 14));
        else if (dive == STAND || dive == JUMP || kdive < 0.2f) ADD(OBJ_KEEPER + defending, x, GOAL_B);
        else ADD(OBJ_KEEPER + (dive == DIVE_L ? 4 : 6) + defending, x, GOAL_B - 20 - (int)(kdive * 22));
    }
    if (phase != SHOW || aim_y < 200) {
        ADD(OBJ_SHADOW + (int)br, (int)bx, (int)(kick_y + (aim_y - kick_y) * flyt) + (int)br);
        ADD(OBJ_BALL + (int)br * 4 + (int)(br / 3), (int)bx, (int)by);
    }
    {   /* shooter */
        int x = 112, y = 172, frame = 0;
        if (phase == RUNUP) {
            int total = LV[difficulty].runup, done = total - timer;
            x = 112 + 20 * done / (total > 0 ? total : 1);
            y = 172 + 8 * done / (total > 0 ? total : 1);
            frame = 1 + ((done / 6) & 1);
            if (frame == 2) frame = 0;
        } else if (phase == FLY || phase == SHOW) {
            x = 134; y = 180;
        }
        ADD(OBJ_SHOOTER + frame * 2 + defending, x, y);
    }
    if (phase == AIM_X || phase == AIM_Y) {       /* aiming reticle */
        int red = phase == AIM_Y;
        ADD(OBJ_VLINE, (int)aim_x, GOAL_T - 10);
        if (red) ADD(OBJ_HLINE + 1, (int)aim_x - 14, (int)aim_y);
        ADD(OBJ_RING + red, (int)aim_x, (int)aim_y);
    }
    if (show_target) ADD(OBJ_RING + 1, (int)aim_x, (int)aim_y);
    return n;
}

/* Scoreboard, panels and text. Drawn on top of everything. */
static void soccer_draw_overlay(void)
{
    if (whistle_flash > 0) {                     /* the referee's whistle */
        rect(44, 158, 4, 2, C_LGREY);
        text_shadow(8, 136, "PHWEET!", C_YELLOW, 1);
        line(50, 156, 56, 150, C_WHITE);
        line(50, 159, 58, 159, C_WHITE);
    }
    if (phase == AIM_X || phase == AIM_Y) {
        char buf[40];
        panel(60, 214, 200, 22);
        text_center(222, phase == AIM_X ? "Z: LOCK LEFT / RIGHT" : "Z: LOCK HEIGHT", C_WHITE, 1);
        if (clock_left > 0) {
            snprintf(buf, sizeof(buf), "CLOCK %d", (clock_left + TICK_HZ - 1) / TICK_HZ);
            text_shadow(250, 196, buf, clock_left < TICK_HZ * 2 ? C_RED : C_WHITE, 1);
        }
    }
    if (phase == WAIT) {
        panel(30, 214, 260, 22);
        text_center(222, defending ? "GET READY... WAIT FOR THE WHISTLE"
                                   : "WAIT FOR THE WHISTLE, THEN SHOOT", C_WHITE, 1);
    }
    if (defending && (phase == RUNUP || phase == FLY)) {
        panel(12, 214, 296, 22);
        text_center(222, dive == STAND ? "LEFT / RIGHT: DIVE   UP: JUMP" : "DIVE!", C_WHITE, 1);
    }
    if (phase == RUNUP || phase == AIM_X) {
        if (whistle_flash > 0) text_center(150, defending ? "DIVE AT THE KICK!" : "SHOOT!", C_YELLOW, 2);
    }
    if (note) text_center(200, note, C_RED, 1);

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
        text_center(80, msg, last_goal != defending ? C_YELLOW : C_RED, msg[0] == 'O' || msg[0] == 'T' ? 2 : 3);
}

/* Changes whenever anything the overlay shows changes. */
static unsigned soccer_overlay_key(void)
{
    unsigned k = 2166136261u;
#define MIX(v) (k = (k ^ (unsigned)(v)) * 16777619u)
    MIX(phase); MIX(defending); MIX(whistle_flash > 0); MIX(shot); MIX(goals); MIX(opponent);
    MIX(dive == STAND); MIX(last_goal);
    MIX(clock_left > 0 ? (clock_left + TICK_HZ - 1) / TICK_HZ : 0);
    MIX(clock_left < TICK_HZ * 2);
    MIX((unsigned)(uintptr_t)note); MIX((unsigned)(uintptr_t)msg);
#undef MIX
    return k;
}

static void soccer_draw(void)
{
    SceneObj o[SCENE_MAX_OBJS];
    int n = soccer_objects(o, SCENE_MAX_OBJS), i;
    soccer_draw_bg(soccer_bg_variant(), 0);
    for (i = 0; i < n; i++) soccer_draw_obj(o[i].kind, o[i].x, o[i].y);
    soccer_draw_overlay();
}

static const Scene SOCCER_SCENE = {
    6, soccer_draw_bg, soccer_bg_variant, soccer_objects, soccer_draw_obj,
    soccer_draw_overlay, soccer_overlay_key
};

const Minigame GAME_SOCCER = {
    "PENALTY SHOOTOUT",
    "SHOOT: WAIT FOR THE REFEREE'S WHISTLE,\n"
    "THEN TAP Z TO LOCK AIM, THEN HEIGHT.\n"
    "DEFEND: AFTER THE WHISTLE THE SHOOTER\n"
    "RUNS UP. DIVE LEFT / RIGHT, OR UP TO JUMP\n"
    "FOR A HIGH SHOT. DIVE TOO EARLY AND THEY\n"
    "MAY SWITCH SIDES. 5 ROUNDS + SUDDEN DEATH.",
    soccer_start, soccer_update, soccer_draw,
    { "SLOW AIM, NO SHOT CLOCK, TARGET SHOWN",
      "8S SHOT CLOCK, TARGET SHOWN AT THE KICK",
      "5S CLOCK, NO TARGET, FAST SHOTS",
      "3.5S CLOCK, KEEPER READS YOU, NO MERCY" },
    &SOCCER_SCENE
};
