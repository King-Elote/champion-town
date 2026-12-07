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
#define R_SPRDRAWN 9
#define KEY_COLOR 0xE3

static int memfd = -1;
static void *base_map = MAP_FAILED;
static volatile uint32_t *eng;           /* word pointer to the engine */
static int eng_real = 1;                 /* 0 when running against engine_open_fake() */
static unsigned overlay_key = 0xFFFFFFFFu;
static int tiles_trophies = -1;
static int sprites_used;

/* What the driver last gave the engine, kept so a C model of the RTL can
 * rebuild the picture the hardware draws (the engine's RAMs are write-only). */
static uint8_t m_tiles[256][256], m_map[64 * 64], m_spr[64][256], m_ov[SCR_H][SCR_W];
static uint32_t m_attr[64], m_sx, m_sy;

/* Extra HUD drawn into the overlay (the live FPS counter), and a key that
 * changes whenever its text changes so the overlay is re-sent. */
void (*engine_hud)(void);
unsigned engine_hud_key;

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
    uint8_t (*tiles)[256] = m_tiles;
    uint8_t *mapbytes = m_map;
    uint8_t cell[256];
    int ntiles = 0, overflow = 0, cx, cy, tx, ty, r, i, d, f;
    int mw = world_map_w(), mh = world_map_h();
    static const int cams_x[2] = { 0, 192 }, cams_y[2] = { 0, 144 };
    uint8_t save[SCR_H][SCR_W];

    memcpy(save, fb, sizeof(fb));
    memset(m_map, 0, sizeof(m_map));
    memset(m_tiles, 0, sizeof(m_tiles));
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
    upload_bytes(OFF_MAP, mapbytes, sizeof(m_map));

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
                    memcpy(m_spr[pat], cell, 256);
                }
    }
    for (i = 0; i < 64; i++) { W(OFF_ATTR + i * 4) = 0; m_attr[i] = 0; }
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
        uint32_t a = (1u << 31) | ((uint32_t)(pat & 63) << 20) |
                     ((uint32_t)(y & 0x3FF) << 10) | (uint32_t)(x & 0x3FF);
        W(OFF_ATTR + i * 4) = a;
        m_attr[i] = a;
    }
    for (; i < sprites_used; i++) { W(OFF_ATTR + i * 4) = 0; m_attr[i] = 0; }
    sprites_used = n;
    REG(R_SX) = m_sx = (uint32_t)camx;
    REG(R_SY) = m_sy = (uint32_t)camy;

    k = world_overlay_key() ^ (engine_hud ? engine_hud_key * 2654435761u : 0);
    if (k != overlay_key) {        /* HUD/dialog changed: re-send overlay */
        memset(fb, KEY_COLOR, sizeof(fb));
        world_draw_overlay();
        if (engine_hud) engine_hud();
        copy_fb();
        memcpy(m_ov, fb, sizeof(m_ov));
        overlay_key = k;
    }
    REG(R_MODE) = 1;
    fpga_frames++;
}

/* ------------------------------------------------- correctness check */
/* Bit-exact C model of video_engine.v in MODE 1: background from the tile
 * map with 10-bit scroll wrap, then the 64 sprites in index order (later
 * ones on top, KEY pixels see-through, clipped to 0..319), then the overlay
 * (KEY see-through). Returns the sprite-line hits the RTL counts. */
static unsigned model_frame(uint8_t out[SCR_H][SCR_W])
{
    unsigned hits = 0;
    int line, x, i;
    for (line = 0; line < SCR_H; line++) {
        unsigned wy = (unsigned)(line + m_sy) & 1023;
        for (x = 0; x < SCR_W; x++) {
            unsigned wx = (unsigned)(x + m_sx) & 1023;
            uint8_t t = m_map[((wy >> 4) * 64 + (wx >> 4)) & 4095];
            out[line][x] = m_tiles[t][(wy & 15) * 16 + (wx & 15)];
        }
        for (i = 0; i < 64; i++) {
            uint32_t a = m_attr[i];
            int sx = (int)(a & 0x3FF), sy = (int)((a >> 10) & 0x3FF), row, c;
            if (!(a >> 31)) continue;
            if (sx & 0x200) sx -= 0x400;
            if (sy & 0x200) sy -= 0x400;
            row = line - sy;
            if (row < 0 || row >= 16) continue;
            hits++;
            for (c = 0; c < 16; c++) {
                int col = (a >> 26) & 1 ? 15 - c : c;
                uint8_t p = m_spr[(a >> 20) & 63][row * 16 + col];
                if (p != KEY_COLOR && sx + c >= 0 && sx + c < SCR_W) out[line][sx + c] = p;
            }
        }
        for (x = 0; x < SCR_W; x++)
            if (m_ov[line][x] != KEY_COLOR) out[line][x] = m_ov[line][x];
    }
    return hits;
}

static uint32_t checksum(const uint8_t *p, int n)
{
    uint32_t h = 2166136261u;                /* FNV-1a */
    while (n--) h = (h ^ *p++) * 16777619u;
    return h;
}

/* Same input (one benchmark walk frame) through both versions:
 *  1. CPU-only: world_draw() renders the frame in software.
 *  2. FPGA: the driver writes tiles/map/sprites/scroll to the engine; the C
 *     model of the RTL rebuilds the picture the hardware draws from them.
 *     The two 320x240 frames must be identical, pixel for pixel.
 *  3. Hardware read-back: the engine's SPR_DRAWN counter (sprite-line hits
 *     it actually rendered in the last frame) must equal the model's count. */
static int check_frames(int frames, int *hw_ok, int *hw_total)
{
    static uint8_t cpu[SCR_H][SCR_W], model[SCR_H][SCR_W];
    int i, bad = 0;
    for (i = 0; i < frames; i++) {
        unsigned hits;
        world_bench_walk(i * 37);
        g_tick = (unsigned long)i * 37;
        world_draw();
        memcpy(cpu, fb, sizeof(cpu));
        engine_frame_world();
        hits = model_frame(model);
        if (memcmp(cpu, model, sizeof(cpu))) {
            int y, x, n = 0;
            for (y = 0; y < SCR_H; y++)
                for (x = 0; x < SCR_W; x++) n += cpu[y][x] != model[y][x];
            if (!bad) printf("  frame %d: %d pixels differ (CPU %08x, FPGA %08x)\n", i, n,
                             (unsigned)checksum(&cpu[0][0], sizeof(cpu)),
                             (unsigned)checksum(&model[0][0], sizeof(model)));
            bad++;
        }
        if (eng_real) {
            /* Let the engine draw this state for two whole frames. */
            engine_wait_frame(); engine_wait_frame(); engine_wait_frame();
            (*hw_total)++;
            if ((REG(R_SPRDRAWN) & 0xFFFF) == (hits & 0xFFFF)) (*hw_ok)++;
            else if (*hw_total - *hw_ok == 1)
                printf("  frame %d: hardware drew %u sprite lines, model expects %u\n",
                       i, (unsigned)(REG(R_SPRDRAWN) & 0xFFFF), hits);
        }
    }
    return bad;
}

/* ------------------------------------------------------------ benchmark */
/* Five independent walks per mode. Measure host render/transfer work;
 * display refresh and the initial graphics upload are outside the timer.
 * cpu_split, when given, receives the CPU path's software-render share. */
static double benchmark_walk(int frames, int accelerated, double *render_ms)
{
    double elapsed = 0, render = 0;
    int i;
    overlay_key = 0xFFFFFFFFu;
    for (i = 0; i < frames; i++) {
        double start, mid;
        world_bench_walk(i);
        g_tick = (unsigned long)i;
        start = now_ms();
        if (accelerated) { engine_frame_world(); mid = start; }
        else { world_draw(); mid = now_ms(); engine_frame_fb(); }
        __sync_synchronize();
        elapsed += now_ms() - start;
        render += mid - start;
    }
    if (render_ms) *render_ms = render / frames;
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
    int size, run, all_ok = 1;
    world_init();
    engine_build_world();
    printf("Champion Town: CPU-only vs FPGA video engine, 320x240 town walk.\n");
    printf("Timer: clock_gettime(CLOCK_MONOTONIC), built with -O2. Median of 5 runs, %d frames each.\n", frames);
    printf("Timed: all ARM work for one frame. CPU-only = software render into a cached RAM\n"
           "frame + copy of the 76.8 KB frame to the engine; FPGA = sprite/scroll register\n"
           "writes. Outside the timer: bitstream load, tile/sprite upload, vsync wait.\n\n");

    for (size = 0; size < 3; size++) {
        int hw_ok = 0, hw_total = 0, bad;
        world_bench_people(counts[size]);
        bad = check_frames(24, &hw_ok, &hw_total);
        printf("Correctness, %d %s: CPU frame vs FPGA frame %s (%d/24 frames identical)",
               counts[size], counts[size] == 1 ? "person" : "people", bad ? "MISMATCH" : "MATCH", 24 - bad);
        if (eng_real) printf("; hardware sprite lines %s (%d/%d)", hw_ok == hw_total ? "MATCH" : "MISMATCH",
                             hw_ok, hw_total);
        printf("\n");
        if (bad || hw_ok != hw_total) all_ok = 0;
    }
    printf("\n%-8s %16s %14s %16s %10s %9s\n", "people", "CPU ms/frame", "(render+copy)",
           "FPGA ms/frame", "speedup", "CPU FPS*");
    for (size = 0; size < 3; size++) {
        double cpu[5], fpga[5], rend[5], r;
        world_bench_people(counts[size]);
        for (run = 0; run < 5; run++) {
            if (run % 2) fpga[run] = benchmark_walk(frames, 1, NULL);
            cpu[run] = benchmark_walk(frames, 0, &r);
            rend[run] = r;
            if (!(run % 2)) fpga[run] = benchmark_walk(frames, 1, NULL);
        }
        qsort(cpu, 5, sizeof(double), compare_ms);
        qsort(fpga, 5, sizeof(double), compare_ms);
        qsort(rend, 5, sizeof(double), compare_ms);
        printf("%-8d %16.4f %6.3f+%-7.3f %16.4f %9.1fx %9.0f\n", counts[size], cpu[2], rend[2],
               cpu[2] - rend[2], fpga[2], cpu[2] / fpga[2], 1000.0 / cpu[2]);
    }
    printf("* frames per second the ARM could produce from its work time alone;\n"
           "  the FPGA version's ARM cost is listed as FPGA ms/frame (its FPS = 1000 / that).\n");
    if (eng_real) printf("FPGA worst line render: %u of 3200 clocks available\n", (unsigned)(REG(R_MAXCYC) & 0xFFFF));
    printf("Result : %s\n", all_ok ? "MATCH" : "MISMATCH");
    world_bench_people(8);
    return all_ok ? 0 : 1;
}

/* Host testing without a board: a RAM stand-in for the engine's registers. */
int engine_open_fake(void)
{
    static uint32_t ram[ENG_SPAN / 4];
    eng = ram;
    eng_real = 0;
    REG(R_ID) = 0x54494C45u;
    return 0;
}
