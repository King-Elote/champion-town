/* Champion Town - shared declarations */
#ifndef GAME_H
#define GAME_H

#include <stdint.h>

#define SCR_W 320
#define SCR_H 240
#define TICK_HZ 60

/* 8-bit RGB332 colour used by the DE10-Nano Computer pixel buffer */
#define RGB(r, g, b) ((uint8_t)(((r) << 5) | ((g) << 2) | (b)))

#define C_BLACK   RGB(0, 0, 0)
#define C_WHITE   RGB(7, 7, 3)
#define C_GREY    RGB(4, 4, 2)
#define C_DGREY   RGB(2, 2, 1)
#define C_LGREY   RGB(6, 6, 3)
#define C_RED     RGB(7, 0, 0)
#define C_DRED    RGB(4, 0, 0)
#define C_GREEN   RGB(0, 6, 0)
#define C_DGREEN  RGB(0, 3, 0)
#define C_BLUE    RGB(0, 2, 3)
#define C_NAVY    RGB(0, 0, 1)
#define C_YELLOW  RGB(7, 7, 0)
#define C_GOLD    RGB(7, 5, 0)
#define C_ORANGE  RGB(7, 3, 0)
#define C_SKIN    RGB(7, 5, 2)
#define C_BROWN   RGB(3, 1, 0)
#define C_PURPLE  RGB(4, 0, 2)
#define C_CYAN    RGB(0, 6, 3)
#define C_PINK    RGB(7, 3, 2)

extern uint8_t fb[SCR_H][SCR_W];
extern unsigned long g_tick;
enum { EASY, MEDIUM, HARD, PRO };
extern int difficulty;

/* ---- hw.c ---- */
int  hw_init(void);
void hw_present(void);
void hw_copy(void);
void hw_shutdown(void);

/* ---- input.c ---- */
enum { K_UP, K_DOWN, K_LEFT, K_RIGHT, K_A, K_B, K_START, K_SHOT, K_QUIT, K_COUNT };
void input_init(void);
void input_poll(void);
void input_shutdown(void);
int  key_held(int k);
int  key_pressed(int k);
int  confirm_pressed(void);      /* A or START */
int  input_keyboards(void);
void input_script(int k);        /* benchmark: this key is pressed until the next call (-1 = none) */

/* ---- gfx.c ---- */
typedef struct {
    uint8_t shirt, cap, brim, hair, skin, shorts;
} Outfit;

void clear(uint8_t c);
void pset(int x, int y, uint8_t c);
void rect(int x, int y, int w, int h, uint8_t c);
void frame_rect(int x, int y, int w, int h, uint8_t c);
void line(int x0, int y0, int x1, int y1, uint8_t c);
void circle_fill(int cx, int cy, int r, uint8_t c);
void circle(int cx, int cy, int r, uint8_t c);
void ellipse_fill(int cx, int cy, int rx, int ry, uint8_t c);
int  text_width(const char *s, int scale);
void text(int x, int y, const char *s, uint8_t c, int scale);
void text_shadow(int x, int y, const char *s, uint8_t c, int scale);
void text_center(int y, const char *s, uint8_t c, int scale);
void panel(int x, int y, int w, int h);
void darken(int x, int y, int w, int h);
void art(int x, int y, const char *const *rows, int w, int h,
         int flip, int scale, const Outfit *o);
void draw_person(int x, int y, int dir, int frame, int scale, const Outfit *o);
void draw_trophy(int x, int y, int lit);
void draw_trophy_big(int x, int y, int scale);
void screenshot(void);
uint32_t rng(void);
void rng_seed(uint32_t s);
int  rnd(int lo, int hi);          /* inclusive */

enum { DIR_DOWN, DIR_UP, DIR_LEFT, DIR_RIGHT };
extern const Outfit OUTFIT_PLAYER;

/* ---- world.c ---- */
void world_init(void);
int  world_update(void);           /* returns game index to launch, or -1 */
void world_draw(void);
void world_return(int game, int won);
void world_say(const char *msg);
extern int g_trophies;
typedef struct { int x, y, dir, frame, id; const Outfit *look; } WSprite;
void world_camera(int *camx, int *camy);
void world_draw_map(int camx, int camy);
int  world_sprites(WSprite *s, int max);
void world_draw_overlay(void);
unsigned world_overlay_key(void);
int  world_bottom_used(void);
int  world_map_w(void);
int  world_map_h(void);
void world_bench_walk(int frame);
void world_bench_people(int count);

/* ---- engine.c (custom FPGA video engine) ---- */
int  engine_open(uint32_t phys);
void engine_close(void);
void engine_build_world(void);
void engine_frame_world(void);
void engine_frame_fb(void);
void engine_wait_frame(void);
struct Scene;
int  engine_frame_scene(const struct Scene *sc);   /* 0 = FPGA drew it, -1 = use the ARM path */
int  engine_benchmark(int frames);
void engine_report(void);
int  engine_open_fake(void);
extern void (*engine_hud)(void);
extern unsigned engine_hud_key;
#define ENGINE_DEFAULT_BASE 0xC4000000u

/* ---- audio.c ---- */
enum {
    SND_KICK, SND_CROWD, SND_RACKET, SND_NET, SND_START,     /* START = starter's pistol */
    SND_WHISTLE, SND_BEEP, SND_GO, SND_BOUNCE, SND_RIM, SND_GROAN, SND_CATCH,
    SND_STEP, SND_SWING, SND_DIVE, SND_POINT, SND_WIN, SND_LOSE, SND_SELECT,
    SND_POST, SND_FOUL, NUM_SOUNDS
};
enum { MUS_NONE, MUS_TOWN, MUS_HALL, MUS_SOCCER, MUS_HOOPS, MUS_TENNIS, MUS_DASH, NUM_MUSIC };
void audio_start(void);
void audio_hall_theme(int enabled);
void audio_music(int theme);
void audio_play(int sound);
void audio_stop(void);
int audio_preview(void);

/* ---- minigames ---- */
/* A minigame that the FPGA engine can draw splits its picture into layers:
 * a static background (FPGA tiles), moving objects that only translate
 * (FPGA sprites), and an overlay of text/HUD (FB overlay). The game's own
 * draw() must draw exactly these layers in this order. */
#define SCENE_MAX_OBJS 40
typedef struct { int kind, x, y; } SceneObj;
typedef struct Scene {
    int      variants;                          /* number of background variants */
    void     (*draw_bg)(int variant, int camx); /* full-screen background seen from camx */
    int      (*bg_variant)(void);               /* variant showing now */
    int      (*objects)(SceneObj *o, int max);  /* moving objects, back to front */
    void     (*draw_obj)(int kind, int x, int y); /* draw one object at its anchor */
    void     (*draw_overlay)(void);             /* text/HUD on top */
    unsigned (*overlay_key)(void);              /* changes when the overlay changes */
    int      (*camera)(void);                   /* NULL: fixed screen; else scroll x in pixels */
    int      col_min, col_max;                  /* scrolling: world tile columns that exist */
} Scene;

typedef struct {
    const char *title;
    const char *howto;
    void (*start)(void);
    int  (*update)(void);          /* 0 = running, 1 = won, 2 = lost */
    void (*draw)(void);
    const char *level_info[4];     /* one line per difficulty for the intro */
    const Scene *scene;            /* non-NULL: the FPGA engine can draw it */
} Minigame;

extern const Minigame GAME_SOCCER, GAME_HOOPS, GAME_TENNIS, GAME_DASH;
extern char g_result[96];
enum { SPORT_SOCCER, SPORT_HOOPS, SPORT_TENNIS, SPORT_DASH, NUM_GAMES };
extern const char *const levels[];
void records_load(void);
extern int records_disabled;
void records_finish(int game, int first, int second, int won);
void records_draw(int level);

#endif
