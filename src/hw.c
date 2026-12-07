/* Video output through the DE10-Nano Computer pixel buffer (HDMI).
 *
 * Same hardware the midterm video.ko driver used, but mapped straight into
 * user space with /dev/mem so a whole frame can be copied per vsync:
 *   pixel DMA controller  0xFF203020  (front, back, resolution, status)
 *   pixel buffers         0xC8000000 / 0xC8020000, 320x240, 8-bit RGB332,
 *                         512-byte row stride
 *   character buffer      0xC9000000, 80x60, 128-byte row stride
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>
#include "game.h"

#define LW_BASE       0xFF200000u
#define LW_SPAN       0x00005000u
#define PIX_CTRL_OFF  0x3020u
#define CHAR_CTRL_OFF 0x3030u
#define PIX_BASE      0xC8000000u
#define PIX_SECOND    0xC8020000u
#define PIX_SPAN      0x00040000u
#define CHAR_BASE     0xC9000000u
#define CHAR_SPAN     0x00002000u

uint8_t fb[SCR_H][SCR_W] __attribute__((aligned(8)));

static int memfd = -1;
static void *lw_map = MAP_FAILED, *pix_map = MAP_FAILED, *chr_map = MAP_FAILED;
static volatile uint32_t *pix_ctrl;
static volatile uint32_t *chr_ctrl;
static volatile uint8_t *pix_mem;
static volatile uint8_t *chr_mem;
static int ready;

static void sleep_us(long us)
{
    struct timespec t = { 0, us * 1000L };
    while (nanosleep(&t, &t) && errno == EINTR) { }
}

/* Status bit 0 stays set until the controller swaps at the next vsync. */
static int wait_swap(void)
{
    int i;
    for (i = 0; i < 1000; i++) {          /* ~100 ms upper bound */
        if (!(pix_ctrl[3] & 1))
            return 0;
        sleep_us(100);
    }
    fprintf(stderr, "video: swap timeout (status %08x)\n", pix_ctrl[3]);
    return -1;
}

static void erase_chars(void)
{
    int x, y;
    for (y = 0; y < 60; y++)
        for (x = 0; x < 80; x++)
            chr_mem[(y << 7) + x] = ' ';
}

static void fill_buffer(uint32_t addr)
{
    volatile uint32_t *p = (volatile uint32_t *)(pix_mem + (addr - PIX_BASE));
    int i;
    for (i = 0; i < (SCR_H * 512) / 4; i++)
        p[i] = 0;
}

int hw_init(void)
{
    uint32_t res, front, back;

    memfd = open("/dev/mem", O_RDWR | O_SYNC);
    if (memfd < 0) { perror("open /dev/mem (run as root)"); return -1; }

    lw_map = mmap(NULL, LW_SPAN, PROT_READ | PROT_WRITE, MAP_SHARED, memfd, LW_BASE);
    pix_map = mmap(NULL, PIX_SPAN, PROT_READ | PROT_WRITE, MAP_SHARED, memfd, PIX_BASE);
    chr_map = mmap(NULL, CHAR_SPAN, PROT_READ | PROT_WRITE, MAP_SHARED, memfd, CHAR_BASE);
    if (lw_map == MAP_FAILED || pix_map == MAP_FAILED || chr_map == MAP_FAILED) {
        perror("mmap");
        hw_shutdown();
        return -1;
    }
    pix_ctrl = (volatile uint32_t *)((uint8_t *)lw_map + PIX_CTRL_OFF);
    chr_ctrl = (volatile uint32_t *)((uint8_t *)lw_map + CHAR_CTRL_OFF);
    pix_mem = (volatile uint8_t *)pix_map;
    chr_mem = (volatile uint8_t *)chr_map;

    res = pix_ctrl[2];
    if ((res & 0xFFFF) != SCR_W || (res >> 16) != SCR_H) {
        fprintf(stderr, "video: expected 320x240 pixel buffer, got %ux%u.\n"
                "Is the DE10-Nano Computer FPGA image loaded?\n",
                res & 0xFFFF, res >> 16);
        hw_shutdown();
        return -1;
    }
    if (wait_swap()) { hw_shutdown(); return -1; }

    front = pix_ctrl[0];
    if (front != PIX_BASE && front != PIX_SECOND) {
        fprintf(stderr, "video: unexpected front buffer %08x\n", front);
        hw_shutdown();
        return -1;
    }
    back = (front == PIX_BASE) ? PIX_SECOND : PIX_BASE;
    fill_buffer(front);
    fill_buffer(back);
    pix_ctrl[1] = back;
    erase_chars();
    ready = 1;
    return 0;
}

/* Copy the RAM frame into the back buffer without swapping (benchmarking). */
void hw_copy(void)
{
    uint32_t back = pix_ctrl[1];
    volatile uint8_t *dst;
    int y, x;
    if (back != PIX_BASE && back != PIX_SECOND)
        back = PIX_SECOND;
    dst = pix_mem + (back - PIX_BASE);
    for (y = 0; y < SCR_H; y++) {
        volatile uint32_t *d = (volatile uint32_t *)(dst + (y << 9));
        const uint32_t *s = (const uint32_t *)fb[y];
        for (x = 0; x < SCR_W / 4; x++)
            d[x] = s[x];
    }
}

void hw_present(void)
{
    uint32_t back = pix_ctrl[1];
    volatile uint8_t *dst;
    int y, x;

    if (back != PIX_BASE && back != PIX_SECOND)
        back = PIX_SECOND;
    dst = pix_mem + (back - PIX_BASE);
    for (y = 0; y < SCR_H; y++) {
        volatile uint32_t *d = (volatile uint32_t *)(dst + (y << 9));
        const uint32_t *s = (const uint32_t *)fb[y];
        for (x = 0; x < SCR_W / 4; x++)
            d[x] = s[x];
    }
    pix_ctrl[0] = 1;            /* request swap at next vsync */
    wait_swap();
}

void hw_shutdown(void)
{
    if (ready) {
        memset(fb, 0, sizeof(fb));
        hw_present();
        hw_present();
    }
    if (chr_map != MAP_FAILED) { erase_chars(); munmap(chr_map, CHAR_SPAN); }
    if (pix_map != MAP_FAILED) munmap(pix_map, PIX_SPAN);
    if (lw_map != MAP_FAILED) munmap(lw_map, LW_SPAN);
    lw_map = pix_map = chr_map = MAP_FAILED;
    ready = 0;
    (void)chr_ctrl;
    if (memfd >= 0) close(memfd);
    memfd = -1;
}
