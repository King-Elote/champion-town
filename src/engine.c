/* Driver for the custom FPGA video engine (fpga/rtl/video_engine.v).
 *
 * Used instead of hw.c when the board runs the Champion Town FPGA image
 * (./champion_town --engine). Same picture, two ways of making it:
 *   ARM mode  : ARM renders the whole frame in software, copies 76.8 KB.
 *   FPGA mode : the engine renders tiles + sprites in hardware; the ARM only
 *               writes the scroll registers and a handful of sprite words.
 */
#define _GNU_SOURCE
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>
#include "game.h"

#define ENG_SPAN   0x80000u
#define OFF_FB     0x00000u
#define OFF_TILES  0x20000u
#define OFF_SPR    0x30000u
#define OFF_MAP    0x34000u
#define OFF_ATTR   0x35000u
#define OFF_REGS   0x36000u
#define R_MODE 0
#define R_SX   1
#define R_SY   2
#define R_KEY  3
#define R_FRAME 4
#define R_STATUS 5
#define R_LINECYC 6
#define R_MAXCYC 7
#define R_ID   8
#define KEY_COLOR 0xE3

static int memfd = -1;
static void *base_map = MAP_FAILED;
static volatile uint32_t *eng;           /* word pointer to the engine */
static unsigned overlay_key = 0xFFFFFFFFu;
static int tiles_trophies = -1;
static int sprites_used;

#define W(off) (eng[(off) / 4])
#define REG(i) (eng[(OFF_REGS / 4) + (i)])

static double now_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1000.0 + t.tv_nsec / 1e6;
}

int engine_open(uint32_t phys)
{
    memfd = open("/dev/mem", O_RDWR | O_SYNC);
    if (memfd < 0) { perror("open /dev/mem"); return -1; }
    base_map = mmap(NULL, ENG_SPAN, PROT_READ | PROT_WRITE, MAP_SHARED, memfd, phys);
    if (base_map == MAP_FAILED) { perror("mmap engine"); close(memfd); return -1; }
    eng = (volatile uint32_t *)base_map;
    if (REG(R_ID) != 0x54494C45u) {
        fprintf(stderr, "engine: no video engine at 0x%08x (ID %08x).\n"
                "Load the Champion Town FPGA image first.\n", phys, REG(R_ID));
        munmap(base_map, ENG_SPAN); close(memfd);
        base_map = MAP_FAILED;
        return -1;
    }
    REG(R_KEY) = KEY_COLOR;
    REG(R_MODE) = 0;
    fprintf(stderr, "engine: Champion Town FPGA video engine found at 0x%08x (ID TILE), "
            "HDMI is driven by the hot-swapped FPGA image.\r\n", phys);
    return 0;
}

static unsigned long fpga_frames, arm_frames;
void engine_report(void)
{
    unsigned long total = fpga_frames + arm_frames;
    if (!total) return;
    fprintf(stderr, "engine: %lu frames drawn by FPGA tiles+sprites (%lu%%), "
            "%lu drawn by ARM into the FPGA frame buffer\r\n",
            fpga_frames, fpga_frames * 100 / total, arm_frames);
}

void engine_close(void)
{
    int i;
    if (base_map == MAP_FAILED) return;
    REG(R_MODE) = 0;
    for (i = 0; i < SCR_W * SCR_H / 4; i++) W(OFF_FB + i * 4) = 0;
    munmap(base_map, ENG_SPAN);
    close(memfd);
    base_map = MAP_FAILED;
}

/* ARM path: copy the software-rendered frame (stride 320 = engine layout). */
static void copy_fb(void)
{
    const uint32_t *s = (const uint32_t *)fb;
    volatile uint32_t *d = &W(OFF_FB);
    int i;
    for (i = 0; i < SCR_W * SCR_H / 4; i++) d[i] = s[i];
}

void engine_frame_fb(void)
{
    arm_frames++;
    copy_fb();
    REG(R_MODE) = 0;
    overlay_key = 0xFFFFFFFFu;     /* overlay must be re-sent for world mode */
}

void engine_wait_frame(void)
{
    uint32_t f = REG(R_FRAME);
    int i;
    for (i = 0; i < 400 && REG(R_FRAME) == f; i++) {
        struct timespec t = { 0, 100000 };
        nanosleep(&t, NULL);
    }
}

/* ---------------------------------------------- upload world graphics */
static int find_or_add(uint8_t tiles[][256], int *n, const uint8_t *t)
{
    int i;
    for (i = 0; i < *n; i++)
        if (!memcmp(tiles[i], t, 256)) return i;
    if (*n >= 256) return -1;
    memcpy(tiles[*n], t, 256);
    return (*n)++;
}

static void upload_bytes(uint32_t off, const uint8_t *src, int bytes)
{
    const uint32_t *s = (const uint32_t *)src;
    int i;
    for (i = 0; i < bytes / 4; i++) W(off + i * 4) = s[i];
}

/* Render the static map in software once, cut it into 16x16 tiles, keep
 * the unique ones (<= 256) and upload tiles + map. Also renders every
 * person pose into the 64 sprite patterns. */
void engine_build_world(void)
{
    static uint8_t tiles[256][256];
    static uint8_t mapbytes[64 * 64];
    uint8_t cell[256];
    int ntiles = 0, overflow = 0, cx, cy, tx, ty, r, i, d, f;
    int mw = world_map_w(), mh = world_map_h();
    static const int cams_x[2] = { 0, 192 }, cams_y[2] = { 0, 144 };
    uint8_t save[SCR_H][SCR_W];

    memcpy(save, fb, sizeof(fb));
    memset(mapbytes, 0, sizeof(mapbytes));
    for (cy = 0; cy < 2; cy++)
        for (cx = 0; cx < 2; cx++) {
            int camx = cams_x[cx], camy = cams_y[cy];
            world_draw_map(camx, camy);
            for (ty = 0; ty < mh; ty++)
                for (tx = 0; tx < mw; tx++) {
                    int px = tx * 16 - camx, py = ty * 16 - camy, idx;
                    /* each tile is taken from the first view that contains it */
                    if (((tx * 16 <= 304) ? 0 : 1) != cx || ((ty * 16 <= 224) ? 0 : 1) != cy)
                        continue;
                    for (r = 0; r < 16; r++) memcpy(cell + r * 16, &fb[py + r][px], 16);
                    idx = find_or_add(tiles, &ntiles, cell);
                    if (idx < 0) { overflow++; idx = 0; }
                    mapbytes[ty * 64 + tx] = (uint8_t)idx;
                }
        }
    upload_bytes(OFF_TILES, &tiles[0][0], ntiles * 256);
    upload_bytes(OFF_MAP, mapbytes, sizeof(mapbytes));

    /* sprite patterns: player 4 dirs x 3 frames (0..11), NPCs 1..3 x 4 dirs (12..23) */
    {
        WSprite s[8];
        int n = world_sprites(s, 8), k;
        for (k = 0; k < n; k++)
            for (d = 0; d < 4; d++)
                for (f = 0; f < (s[k].id == 0 ? 3 : 1); f++) {
                    int pat = s[k].id == 0 ? d * 3 + f : 12 + (s[k].id - 1) * 4 + d;
                    rect(0, 0, 16, 16, KEY_COLOR);
                    draw_person(2, 0, d, f, 1, s[k].look);
                    for (r = 0; r < 16; r++) memcpy(cell + r * 16, &fb[r][0], 16);
                    upload_bytes(OFF_SPR + pat * 256, cell, 256);
                }
    }
    for (i = 0; i < 64; i++) W(OFF_ATTR + i * 4) = 0;
    sprites_used = 0;
    memcpy(fb, save, sizeof(fb));
    tiles_trophies = g_trophies;
    overlay_key = 0xFFFFFFFFu;
    fprintf(stderr, "engine: %d unique tiles%s\r\n", ntiles,
            overflow ? " (some tiles did not fit, shown as tile 0)" : "");
}

/* FPGA path: per-frame ARM work is just registers and sprite words. */
void engine_frame_world(void)
{
    WSprite s[8];
    int camx, camy, n, i;
    unsigned k;

    if (tiles_trophies != g_trophies) engine_build_world();   /* trophies on buildings */
    world_camera(&camx, &camy);
    n = world_sprites(s, 8);
    for (i = 0; i < n; i++) {
        int pat = s[i].id == 0 ? s[i].dir * 3 + s[i].frame : 12 + (s[i].id - 1) * 4 + s[i].dir;
        int x = s[i].x - 2 - camx, y = s[i].y - camy;
        W(OFF_ATTR + i * 4) = (1u << 31) | ((uint32_t)(pat & 63) << 20) |
                              ((uint32_t)(y & 0x3FF) << 10) | (uint32_t)(x & 0x3FF);
    }
    for (; i < sprites_used; i++) W(OFF_ATTR + i * 4) = 0;
    sprites_used = n;
    REG(R_SX) = (uint32_t)camx;
    REG(R_SY) = (uint32_t)camy;

    k = world_overlay_key();
    if (k != overlay_key) {        /* HUD/dialog changed: re-send overlay */
        memset(fb, KEY_COLOR, sizeof(fb));
        world_draw_overlay();
        copy_fb();
        overlay_key = k;
    }
    REG(R_MODE) = 1;
    fpga_frames++;
}

/* ------------------------------------------------------------ benchmark */
/* Five independent walks per mode. Measure host render/transfer work;
 * display refresh and the initial graphics upload are outside the timer. */
static double benchmark_walk(int frames, int accelerated)
{
    double elapsed = 0;
    int i;
    overlay_key = 0xFFFFFFFFu;
    for (i = 0; i < frames; i++) {
        double start;
        world_bench_walk(i);
        g_tick = (unsigned long)i;
        start = now_ms();
        if (accelerated) engine_frame_world();
        else { world_draw(); engine_frame_fb(); }
        __sync_synchronize();
        elapsed += now_ms() - start;
    }
    return elapsed / frames;
}

static int compare_ms(const void *a, const void *b)
{
    double x = *(const double *)a, y = *(const double *)b;
    return (x > y) - (x < y);
}

int engine_benchmark(int frames)
{
    static const int counts[] = { 1, 2, 4 };
    int size, run;
    world_init();
    engine_build_world();
    printf("320x240 town, %d frames per walk, five runs; median ARM work in ms/frame.\n", frames);
    printf("Includes rendering/register writes and copies; excludes setup and vsync.\n");
    for (size = 0; size < 3; size++) {
        double cpu[5], fpga[5];
        world_bench_people(counts[size]);
        for (run = 0; run < 5; run++) {
            if (run % 2) fpga[run] = benchmark_walk(frames, 1);
            cpu[run] = benchmark_walk(frames, 0);
            if (!(run % 2)) fpga[run] = benchmark_walk(frames, 1);
        }
        qsort(cpu, 5, sizeof(double), compare_ms);
        qsort(fpga, 5, sizeof(double), compare_ms);
        printf("%d people: CPU %.4f ms, accelerated %.4f ms, ARM-time speedup %.2fx\n",
               counts[size], cpu[2], fpga[2], cpu[2] / fpga[2]);
    }
    world_bench_people(8);
    return 0;
}
