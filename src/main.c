/* Champion Town - an original top-down sports adventure for the DE10-Nano.
 *
 * Video: DE10-Nano Computer pixel buffer -> HDMI (see hw.c)
 * Input: USB keyboard on the board (evdev), or the serial console.
 */
#define _GNU_SOURCE
#include <errno.h>
#include <math.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include "game.h"

char g_result[96];
int difficulty = MEDIUM;
const char *const levels[] = { "EASY", "MEDIUM", "HARD", "PRO" };

static const Minigame *const games[NUM_GAMES] = {
    &GAME_SOCCER, &GAME_HOOPS, &GAME_TENNIS, &GAME_DASH
};

enum { S_TITLE, S_WORLD, S_INTRO, S_PLAY, S_RESULT };

static volatile sig_atomic_t quit_flag;
static void on_signal(int sig) { (void)sig; quit_flag = 1; }

static int state, cur_game, last_outcome;
static int use_engine, cpu_renderer;
static int wipe;            /* >0: closing wipe frames remaining */
static int wipe_to;         /* state to enter after the wipe */

static void go(int s);
static const int game_music[NUM_GAMES] = { MUS_SOCCER, MUS_HOOPS, MUS_TENNIS, MUS_DASH };

static void start_game(void)
{
    games[cur_game]->start();
    audio_music(game_music[cur_game]);
    go(S_PLAY);
}

static void show_result(int outcome)
{
    last_outcome = outcome;
    state = S_RESULT;
    audio_music(MUS_NONE);
    audio_play(outcome == 1 ? SND_WIN : SND_LOSE);
}

static void back_to_town(void)
{
    audio_music(MUS_TOWN);
    go(S_WORLD);
}

/* ------------------------------------------------- live metric (HUD) */
/* Frames shown in the last second and the ARM's average work per frame
 * (drawing + handing the frame to the display), timed with the same
 * CLOCK_MONOTONIC clock as the benchmark. */
static char hud_text[48];
static unsigned hud_version;

static void hud_draw(void)
{
    /* Bottom-left corner, above the door hint or dialog in town. */
    int w = text_width(hud_text, 1), x = 4, y = SCR_H - 10;
    if (!hud_text[0]) return;
    if (state == S_WORLD) {
        int used = world_bottom_used();
        if (used >= SCR_H) return;                 /* Hall of Fame screen */
        y -= used;
    }
    rect(x - 2, y - 2, w + 4, 11, C_BLACK);
    text(x, y, hud_text, C_YELLOW, 1);
}

static void hud_update(double now, double work_ms, int fpga)
{
    static double t0, work, last_print;
    static int frames, fpga_frames;
    if (t0 == 0) t0 = last_print = now;
    work += work_ms; frames++; fpga_frames += fpga;
    if (now - t0 >= 1.0) {
        double ms = work / frames;
        const char *who = fpga_frames * 2 > frames ? "FPGA" : "ARM";
        snprintf(hud_text, sizeof(hud_text), "%s %d FPS  ARM %.2f MS", who,
                 (int)(frames / (now - t0) + 0.5), ms);
        hud_version++;
        engine_hud_key = hud_version;
        if (now - last_print >= 5.0) {
            fprintf(stderr, "[%s] %.1f fps shown, ARM work %.3f ms/frame (ARM could do %.0f fps)\r\n",
                    who, frames / (now - t0), ms, ms > 0 ? 1000.0 / ms : 0.0);
            last_print = now;
        }
        t0 = now; work = 0; frames = fpga_frames = 0;
    }
}

static double now_s(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec + t.tv_nsec / 1e9;
}

static void go(int s)
{
    wipe = 24;
    wipe_to = s;
}

/* ------------------------------------------------------------- title */
static void title_draw(void)
{
    int i, y;
    for (y = 0; y < SCR_H; y++) {
        int b = y * 8 / SCR_H;
        rect(0, y, SCR_W, 1, y < 150 ? RGB(b / 3, 2 + b / 2, 3) : RGB(1, 5, 0));
    }
    /* skyline of sport buildings */
    {
        static const uint8_t roofs[4] = { RGB(0, 5, 0), RGB(7, 3, 0), RGB(0, 3, 3), RGB(6, 0, 1) };
        for (i = 0; i < 4; i++) {
            int x = 18 + i * 76;
            rect(x, 112, 64, 38, RGB(6, 6, 2));
            rect(x - 2, 100, 68, 14, roofs[i]);
            rect(x + 26, 132, 12, 18, RGB(3, 1, 0));
        }
    }
    /* bouncing balls */
    for (i = 0; i < 4; i++) {
        double t = g_tick / 30.0 + i * 1.3;
        int x = 50 + i * 74, yb = 178 - (int)(fabs(sin(t)) * 40);
        static const uint8_t bc[4] = { C_WHITE, C_ORANGE, RGB(6, 7, 0), C_RED };
        ellipse_fill(x, 182, 6, 2, RGB(0, 3, 0));
        circle_fill(x, yb, 6, bc[i]);
        circle(x, yb, 6, C_BLACK);
    }
    text_center(22, "CHAMPION", C_YELLOW, 4);
    text_center(58, "TOWN", C_WHITE, 4);
    text_center(90, "A SPORTS ADVENTURE ON THE DE10-NANO", C_WHITE, 1);
    if ((g_tick / 30) % 2) text_center(200, "PRESS ENTER", C_YELLOW, 2);
    text_center(224, input_keyboards() ? "USB KEYBOARD READY" : "PLUG IN A USB KEYBOARD", C_LGREY, 1);
}

/* ------------------------------------------------------- intro/result */
static void intro_draw(void)
{
    const Minigame *g = games[cur_game];
    char level[48];
    clear(RGB(0, 0, 1));
    panel(10, 10, SCR_W - 20, SCR_H - 20);
    text_center(24, g->title, C_YELLOW, 2);
    text(24, 56, g->howto, C_WHITE, 1);
    snprintf(level, sizeof(level), "LEFT / RIGHT: DIFFICULTY  %s", levels[difficulty]);
    text_center(140, level, C_YELLOW, 1);
    if (g->level_info[difficulty]) text_center(152, g->level_info[difficulty], C_CYAN, 1);
    text(24, 168, "CONTROLS: ARROWS/WASD, Z/SPACE = ACTION", C_LGREY, 1);
    if ((g_tick / 25) % 2) text_center(190, "ENTER: PLAY", C_GREEN, 2);
    text_center(212, "X / ESC: BACK TO TOWN", C_LGREY, 1);
}

static void result_draw(void)
{
    games[cur_game]->draw();
    darken(0, 0, SCR_W, SCR_H);
    panel(30, 60, SCR_W - 60, 110);
    if (last_outcome == 1) {
        text_center(76, "YOU WIN!", C_YELLOW, 3);
        draw_trophy_big(148, 98, 2);
    } else {
        text_center(76, "NOT THIS TIME", C_RED, 2);
    }
    text_center(124, g_result, C_WHITE, 1);
    text_center(142, "ENTER: TOWN    Z: PLAY AGAIN", C_GREEN, 1);
}

/* --------------------------------------------------------------- loop */
static void update(void)
{
    int r;
    if (wipe > 0) {
        if (--wipe == 12) state = wipe_to;
        return;
    }
    switch (state) {
    case S_TITLE:
        if (confirm_pressed()) go(S_WORLD);
        break;
    case S_WORLD:
        r = world_update();
        if (r >= 0) { cur_game = r; go(S_INTRO); }
        break;
    case S_INTRO:
        if (key_pressed(K_LEFT) && difficulty > EASY) { difficulty--; audio_play(SND_SELECT); }
        if (key_pressed(K_RIGHT) && difficulty < PRO) { difficulty++; audio_play(SND_SELECT); }
        if (key_pressed(K_B)) { world_return(cur_game, 0); go(S_WORLD); }
        else if (confirm_pressed()) start_game();
        break;
    case S_PLAY:
        if (key_pressed(K_B) && cur_game != 3) {  /* ESC quits a game (not mid-sprint mash) */
            snprintf(g_result, sizeof(g_result), "YOU LEFT THE GAME EARLY.");
            show_result(2);
            break;
        }
        r = games[cur_game]->update();
        if (r) show_result(r);
        break;
    case S_RESULT:
        if (key_pressed(K_START) || key_pressed(K_B)) {
            world_return(cur_game, last_outcome == 1);
            back_to_town();
        } else if (key_pressed(K_A)) {
            if (last_outcome == 1) world_return(cur_game, 1);
            start_game();
        }
        break;
    }
}

static void draw(void)
{
    switch (state) {
    case S_TITLE: title_draw(); break;
    case S_WORLD: world_draw(); break;
    case S_INTRO: intro_draw(); break;
    case S_PLAY:  games[cur_game]->draw(); break;
    case S_RESULT: result_draw(); break;
    }
    if (wipe > 0) {
        int h = wipe > 12 ? (24 - wipe) : wipe;     /* 0..12..0 */
        int y;
        for (y = 0; y < SCR_H; y += 20)
            rect(0, y, SCR_W, h * 20 / 12, C_BLACK);
    }
}

/* ARM-only benchmark: time software rendering and the frame copy to the
 * FPGA pixel buffer per scene, with no vsync wait. */
static void bench_scene(const char *name, int scene, int n)
{
    double r = 0, c = 0, a, b, d;
    int i;
    state = scene;
    for (i = 0; i < n; i++) {
        g_tick++;
        a = now_s();
        draw();
        b = now_s();
        hw_copy();
        d = now_s();
        r += b - a;
        c += d - b;
    }
    r = r * 1000 / n;
    c = c * 1000 / n;
    printf("%-14s render %6.3f ms  copy %6.3f ms  total %6.3f ms  -> %6.1f fps max\n",
           name, r, c, r + c, 1000.0 / (r + c));
}

static int run_benchmark(int n)
{
    int g;
    static const char *const names[NUM_GAMES] = { "soccer", "hoops", "tennis", "sprint" };
    printf("ARM-only benchmark, %d frames per scene, 320x240x8bpp\n", n);
    bench_scene("title", S_TITLE, n);
    bench_scene("overworld", S_WORLD, n);
    for (g = 0; g < NUM_GAMES; g++) {
        cur_game = g;
        games[g]->start();
        bench_scene(names[g], S_PLAY, n);
    }
    return 0;
}

int main(int argc, char **argv)
{
    struct sigaction sa;
    double t, acc = 0, last, t0;
    unsigned long frames = 0;
    const double dt = 1.0 / TICK_HZ;

    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = on_signal;
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);
    sigaction(SIGHUP, &sa, NULL);

    if (argc == 2 && !strcmp(argv[1], "--audio-preview")) return audio_preview();

    /* --check: run the CPU-vs-FPGA-model comparison and timing without a
     * board (a RAM stand-in replaces the engine). For PCs and the VM. */
    if (argc >= 2 && !strcmp(argv[1], "--check")) {
        engine_open_fake();
        return engine_benchmark(argc >= 3 && atoi(argv[2]) > 0 ? atoi(argv[2]) : 120);
    }

    /* --engine [hexbase] / --engine-bench [frames]: use the custom FPGA image */
    if (argc >= 2 && !strncmp(argv[1], "--engine", 8)) {
        use_engine = 1;
        cpu_renderer = !strcmp(argv[1], "--engine-cpu");
        if (engine_open(argc >= 3 && !strcmp(argv[1], "--engine") ? (uint32_t)strtoul(argv[2], NULL, 16)
                                                                    : ENGINE_DEFAULT_BASE)) return 1;
        if (!strcmp(argv[1], "--engine-bench")) {
            int r = engine_benchmark(argc >= 3 && atoi(argv[2]) > 0 ? atoi(argv[2]) : 600);
            engine_close();
            return r;
        }
    } else if (hw_init()) return 1;
    input_init();
    world_init();
    srand((unsigned)time(NULL));
    { int i, n = (int)(time(NULL) % 97); for (i = 0; i < n; i++) rng(); }
    fprintf(stderr, "Champion Town running. Keyboards found: %d. F10 or Ctrl+C quits.\r\n",
            input_keyboards());
    fprintf(stderr, "Renderer: %s\r\n", !use_engine ? "original DE10-Nano Computer pixel buffer (no custom FPGA engine)"
            : cpu_renderer ? "FPGA engine image, ARM draws every frame (--engine-cpu comparison mode)"
            : "FPGA engine: town, soccer, hoops and tennis drawn by FPGA tiles+sprites; the dash is drawn by ARM into the FPGA frame buffer");

    if (argc == 3 && !strcmp(argv[1], "--bench")) {
        int r = run_benchmark(atoi(argv[2]) > 0 ? atoi(argv[2]) : 300);
        input_shutdown();
        hw_shutdown();
        return r;
    }
    engine_hud = hud_draw;
    audio_start();
    records_load();
    state = S_TITLE;
    if (argc == 3 && !strcmp(argv[1], "--game")) {      /* jump straight to a minigame */
        cur_game = atoi(argv[2]);
        if (cur_game >= 0 && cur_game < NUM_GAMES) state = S_INTRO;
        else cur_game = 0;
    }
    last = t0 = now_s();
    while (!quit_flag) {
        int steps = 0;
        t = now_s();
        acc += t - last;
        last = t;
        if (acc > 0.25) acc = 0.25;
        while (acc >= dt && steps < 4) {
            input_poll();
            if (key_pressed(K_QUIT)) quit_flag = 1;
            update();
            acc -= dt;
            steps++;
        }
        {
            double w0 = now_s();
            int fpga = 0;
            if (use_engine) {
                if (!cpu_renderer && state == S_WORLD && wipe == 0) { engine_frame_world(); fpga = 1; } /* FPGA draws */
                else if (!cpu_renderer && state == S_PLAY && wipe == 0 &&
                         !engine_frame_scene(games[cur_game]->scene)) fpga = 1;                    /* FPGA draws */
                else { draw(); hud_draw(); engine_frame_fb(); }                                       /* ARM draws */
                hud_update(now_s(), (now_s() - w0) * 1000.0, fpga);
                engine_wait_frame();
            } else {
                draw();
                hud_draw();
                if (key_pressed(K_SHOT)) screenshot();
                hud_update(now_s(), (now_s() - w0) * 1000.0, 0);
                hw_present();
            }
        }
        frames++;
    }
    input_shutdown();
    audio_stop();
    if (use_engine) { engine_report(); engine_close(); } else hw_shutdown();
    fprintf(stderr, "%lu frames, %lu ticks in %.1f s (%.1f fps)\r\n", frames, g_tick,
            now_s() - t0, frames / (now_s() - t0));
    return 0;
}
