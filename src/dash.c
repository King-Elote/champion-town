/* Sprint Arena: 100 m dash. Alternate LEFT and RIGHT to run. */
#include <stdio.h>
#include "game.h"

#define RUNNERS 4
#define PX_PER_M 30
#define LANE_TOP 116
#define LANE_H 28
#define PLAYER_LANE 2

static const struct {
    float cpu;          /* rivals' base top speed, m/s */
    float stumble;      /* speed kept after pressing the same key twice */
    int false_start;    /* pressing before GO: 0 ignored, else frames frozen */
} LV[4] = {
    /* EASY   */ { 5.4f, 0.85f, 0 },
    /* MEDIUM */ { 6.7f, 0.75f, 0 },
    /* HARD   */ { 7.8f, 0.65f, 40 },
    /* PRO    */ { 8.8f, 0.55f, 60 },
};

static float pos[RUNNERS], spd[RUNNERS], top[RUNNERS], finish_t[RUNNERS];
static int last_key, count, race_t, done_t, stumble, frozen, false_flash;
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
        top[i] = LV[difficulty].cpu + i * 0.3f + rnd(0, 30) / 100.0f;   /* m/s */
    }
    last_key = -1;
    count = 180;
    race_t = 0; done_t = 0; stumble = 0; frozen = 0; false_flash = 0;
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
        if (count == 180 || count == 120 || count == 60) audio_play(SND_BEEP);
        if (LV[difficulty].false_start && !frozen && count < 150 &&
            (key_pressed(K_LEFT) || key_pressed(K_RIGHT))) {
            frozen = LV[difficulty].false_start;   /* stuck in the blocks after the gun */
            false_flash = 90;
            audio_play(SND_FOUL);
        }
        if (--count == 0) { audio_play(SND_START); audio_play(SND_GO); }
        return 0;
    }
    race_t++;
    if (false_flash) false_flash--;
    /* player input */
    if (frozen) frozen--;
    else if (finish_t[PLAYER_LANE] == 0) {
        int k = key_pressed(K_LEFT) ? 0 : key_pressed(K_RIGHT) ? 1 : -1;
        if (k >= 0) {
            if (k != last_key) { spd[PLAYER_LANE] += 1.0f; audio_play(SND_STEP); }
            else { spd[PLAYER_LANE] *= LV[difficulty].stumble; stumble = 20; audio_play(SND_BOUNCE); }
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
            if (pos[i] >= 100) {
                finish_t[i] = race_t / (float)TICK_HZ;
                if (i == PLAYER_LANE) audio_play(place_of(i) == 1 ? SND_CROWD : SND_GROAN);
            }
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

/* ------------------------------------------------------------------ drawing
 * Three layers, like soccer.c: the track, stands and crowd are a scrolling
 * FPGA tile background (the crowd repeats every 160 px of track and
 * scrolls with it; 3 variants: still and two cheering phases); the runners,
 * the arrow over you and the HUD numbers and speed bar are FPGA sprites; the
 * countdown and messages are the overlay. dash_draw() (the ARM path) draws
 * the same layers in the same order. */
#define CROWD_P 160
#define CROWD_N 28
enum { OBJ_RUNNER = 1 /* + lane * 2 + frame */, OBJ_ARROW = 9, OBJ_BAR_BG, OBJ_BAR_Y, OBJ_BAR_G, OBJ_BAR_MASK,
       OBJ_GLYPH = 32 /* + character */ };

static int dash_camera(void) { return (int)(pos[PLAYER_LANE] * PX_PER_M) - 90; }

static int floor_div(int a, int b) { return a >= 0 ? a / b : -((-a + b - 1) / b); }

static void dash_draw_bg(int v, int cam)
{
    int i, k, m;
    char buf[48];
    /* sky, HUD bar, stands and crowd */
    rect(0, 0, SCR_W, 40, RGB(3, 5, 3));
    rect(0, 0, SCR_W, 18, RGB(0, 0, 1));
    rect(0, 40, SCR_W, 60, RGB(2, 2, 2));
    for (k = floor_div(cam - 10, CROWD_P); k * CROWD_P - cam < SCR_W + 10; k++)
        for (i = 0; i < CROWD_N; i++) {
            static const uint8_t cc[] = { C_RED, C_WHITE, C_YELLOW, C_CYAN, C_PINK, C_ORANGE };
            int x = k * CROWD_P + (i * 23) % CROWD_P - cam;
            int hop = (v && ((i + v - 1) & 1) == 0) ? 2 : 0;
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
}

static int dash_bg_variant(void) { return count == 0 ? 1 + (int)((g_tick / 5) & 1) : 0; }

static void dash_draw_obj(int kind, int x, int y)
{
    if (kind >= OBJ_RUNNER && kind < OBJ_RUNNER + 2 * RUNNERS) {
        int lane = (kind - OBJ_RUNNER) / 2;
        draw_person(x, y, DIR_RIGHT, (kind - OBJ_RUNNER) & 1, 2, &looks[lane]);
    } else if (kind == OBJ_ARROW) {
        rect(x - 3, y - 2, 7, 2, C_YELLOW);
        rect(x - 1, y, 3, 2, C_YELLOW);
    } else if (kind == OBJ_BAR_BG) rect(x, y, 84, 8, C_DGREY);
    else if (kind == OBJ_BAR_Y) rect(x, y, 16, 8, C_YELLOW);
    else if (kind == OBJ_BAR_G) rect(x, y, 16, 8, C_GREEN);
    else if (kind == OBJ_BAR_MASK) rect(x, y, 16, 8, RGB(0, 0, 1));
    else if (kind > OBJ_GLYPH && kind < OBJ_GLYPH + 96) {
        char s[2] = { (char)(kind - OBJ_GLYPH), 0 };
        text(x, y, s, C_WHITE, 1);
    }
}

#define ADD(k, ax, ay) do { if (n < max) { o[n].kind = (k); o[n].x = (ax); o[n].y = (ay); n++; } } while (0)

static int add_text(SceneObj *o, int n, int max, int x, int y, const char *s)
{
    for (; *s; s++, x += 6)
        if (*s != ' ') ADD(OBJ_GLYPH + (unsigned char)*s, x, y);
    return n;
}

static int dash_objects(SceneObj *o, int max)
{
    int i, n = 0, cam = dash_camera();
    char buf[48];
    /* runners */
    for (i = 0; i < RUNNERS; i++) {
        int x = (int)(pos[i] * PX_PER_M) - cam - 12;
        int y = LANE_TOP + i * LANE_H - 8;
        int frame = (count == 0 && spd[i] > 0.5f) ? 1 + ((int)(pos[i] * 1.6f) & 1) : 0;
        if (x < -30 || x > SCR_W + 10) continue;
        ADD(OBJ_RUNNER + i * 2 + (frame == 2 ? 0 : frame), x, y);
        if (i == PLAYER_LANE) ADD(OBJ_ARROW, x + 12, y - 6);
    }
    /* HUD numbers and the speed bar */
    snprintf(buf, sizeof(buf), "%.1f M", pos[PLAYER_LANE] > 100 ? 100.0f : pos[PLAYER_LANE]);
    n = add_text(o, n, max, 6, 6, buf);
    snprintf(buf, sizeof(buf), "TIME %.2f", race_t / (float)TICK_HZ);
    n = add_text(o, n, max, 120, 6, buf);
    ADD(OBJ_BAR_BG, 230, 5);
    {   /* rect(230, 5, w, 8) as 16-wide blocks; a short bar is trimmed by a HUD-coloured mask */
        int w = (int)(spd[PLAYER_LANE] * 7), kind = spd[PLAYER_LANE] > 9 ? OBJ_BAR_G : OBJ_BAR_Y;
        if (w > 0) {
            for (i = 16; i <= w; i += 16) ADD(kind, 230 + i - 16, 5);
            if (w % 16) ADD(kind, 230 + w - 16, 5);
            if (w < 16) ADD(OBJ_BAR_MASK, 214, 5);
        }
    }
    return n;
}

static void dash_draw_overlay(void)
{
    if (count > 0) {
        const char *c = count > 120 ? "3" : count > 60 ? "2" : "1";
        text_center(150, c, C_YELLOW, 5);
        if (count > 150) text_center(200, "ALTERNATE LEFT / RIGHT!", C_WHITE, 1);
    } else if (race_t < 40) {
        text_center(150, "GO!", C_GREEN, 5);
    }
    if (stumble) text_center(30, "STUMBLE! ALTERNATE KEYS!", C_RED, 1);
    if (false_flash) text_center(40, "FALSE START! WAIT FOR GO", C_RED, 1);
    if (finish_t[PLAYER_LANE] > 0) {
        int p = place_of(PLAYER_LANE);
        static const char *const nth[] = { "", "1ST PLACE!", "2ND PLACE", "3RD PLACE", "4TH PLACE" };
        text_center(150, nth[p], p == 1 ? C_YELLOW : C_WHITE, 3);
    }
}

static unsigned dash_overlay_key(void)
{
    unsigned k = 2166136261u;
#define MIX(v) (k = (k ^ (unsigned)(v)) * 16777619u)
    MIX(count > 120 ? 3 : count > 60 ? 2 : count > 0 ? 1 : 0); MIX(count > 150);
    MIX(count == 0 && race_t < 40); MIX(stumble != 0); MIX(false_flash != 0);
    MIX(finish_t[PLAYER_LANE] > 0 ? place_of(PLAYER_LANE) : 0);
#undef MIX
    return k;
}

static void dash_draw(void)
{
    SceneObj o[SCENE_MAX_OBJS];
    int n = dash_objects(o, SCENE_MAX_OBJS), i;
    dash_draw_bg(dash_bg_variant(), dash_camera());
    for (i = 0; i < n; i++) dash_draw_obj(o[i].kind, o[i].x, o[i].y);
    dash_draw_overlay();
}

/* The camera runs from -90 (start) to about 3,040 px (a few metres past the
 * finish line): world tile columns -8 .. 216. */
static const Scene DASH_SCENE = {
    3, dash_draw_bg, dash_bg_variant, dash_objects, dash_draw_obj,
    dash_draw_overlay, dash_overlay_key, dash_camera, -8, 216
};

const Minigame GAME_DASH = {
    "100 METER DASH",
    "WHEN THE COUNTDOWN ENDS, PRESS LEFT AND\n"
    "RIGHT ONE AFTER THE OTHER, AS FAST AS\n"
    "YOU CAN. PRESSING THE SAME KEY TWICE\n"
    "MAKES YOU STUMBLE AND SLOW DOWN.\n"
    "ON HARD AND PRO, MOVING BEFORE GO IS A\n"
    "FALSE START. FINISH FIRST TO WIN.",
    dash_start, dash_update, dash_draw,
    { "SLOW RIVALS, SOFT STUMBLES",
      "RIVALS RUN A SOLID PACE",
      "FAST RIVALS, FALSE STARTS COST YOU",
      "ELITE RIVALS, HARSH STUMBLES" },
    &DASH_SCENE
};
