/* Keyboard input.
 *
 * Primary: a USB keyboard on the board's OTG port, read through Linux evdev
 * (/dev/input/eventN). Keyboards are grabbed so keystrokes do not also go to
 * a login console, and the device list is rescanned so the keyboard can be
 * plugged in (or replugged) while the game runs.
 *
 * Secondary: the serial terminal the game was started from (stdin), so the
 * game can also be driven from PuTTY/COM port during development.
 */
#define _GNU_SOURCE
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/input.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <termios.h>
#include <unistd.h>
#include "game.h"

#define MAX_KBD 8
#define TTY_HOLD_TICKS 7

static int kbd_fd[MAX_KBD];
static int kbd_count;
static unsigned char code_down[KEY_MAX + 1];
static int tty_hold[K_COUNT];
/* The VM controller sends a four-bit direction snapshot every 50 ms.
 * Expire a lost connection, but react immediately to an explicit release. */
static unsigned vm_dirs;
static unsigned long vm_tick;
static int pressed[K_COUNT];
static int pressed_next[K_COUNT];
static int tty_ok;
static int tty_seen;            /* input arrived from the VM controls / serial */
static struct termios tty_saved;
static unsigned long last_scan;

#define BIT_SET(a, b) ((a[(b) / (8 * sizeof(long))] >> ((b) % (8 * sizeof(long)))) & 1UL)

static int map_code(int code)
{
    switch (code) {
    case KEY_UP: case KEY_W: case KEY_KP8: return K_UP;
    case KEY_DOWN: case KEY_S: case KEY_KP2: return K_DOWN;
    case KEY_LEFT: case KEY_A: case KEY_KP4: return K_LEFT;
    case KEY_RIGHT: case KEY_D: case KEY_KP6: return K_RIGHT;
    case KEY_Z: case KEY_SPACE: case KEY_J: return K_A;
    case KEY_X: case KEY_K: case KEY_ESC: case KEY_BACKSPACE: return K_B;
    case KEY_ENTER: case KEY_KPENTER: return K_START;
    case KEY_P: case KEY_F12: case KEY_SYSRQ: return K_SHOT;
    case KEY_F10: return K_QUIT;
    default: return -1;
    }
}

static void scan_keyboards(void)
{
    char path[64];
    int i, fd;
    unsigned long evbits[(EV_MAX + 8 * sizeof(long)) / (8 * sizeof(long))];
    unsigned long keybits[(KEY_MAX + 8 * sizeof(long)) / (8 * sizeof(long))];

    for (i = 0; i < 32 && kbd_count < MAX_KBD; i++) {
        snprintf(path, sizeof(path), "/dev/input/event%d", i);
        fd = open(path, O_RDONLY | O_NONBLOCK);
        if (fd < 0)
            continue;
        memset(evbits, 0, sizeof(evbits));
        memset(keybits, 0, sizeof(keybits));
        if (ioctl(fd, EVIOCGBIT(0, sizeof(evbits)), evbits) < 0 ||
            !BIT_SET(evbits, EV_KEY) ||
            ioctl(fd, EVIOCGBIT(EV_KEY, sizeof(keybits)), keybits) < 0 ||
            !(BIT_SET(keybits, KEY_SPACE) || BIT_SET(keybits, KEY_ENTER) ||
              BIT_SET(keybits, KEY_UP))) {
            close(fd);
            continue;
        }
        {
            char name[128] = "keyboard";
            ioctl(fd, EVIOCGNAME(sizeof(name) - 1), name);
            ioctl(fd, EVIOCGRAB, 1);
            fprintf(stderr, "input: using %s (%s)\r\n", path, name);
        }
        kbd_fd[kbd_count++] = fd;
    }
}

static void drop_keyboard(int i)
{
    close(kbd_fd[i]);
    kbd_fd[i] = kbd_fd[--kbd_count];
    memset(code_down, 0, sizeof(code_down));
    fprintf(stderr, "input: keyboard removed\r\n");
}

void input_init(void)
{
    struct termios t;
    kbd_count = 0;
    scan_keyboards();
    if (isatty(0) && tcgetattr(0, &tty_saved) == 0) {
        t = tty_saved;
        t.c_lflag &= ~(ICANON | ECHO | ISIG | IEXTEN);
        t.c_iflag &= ~(IXON | ICRNL | INLCR);
        t.c_cc[VMIN] = 0;
        t.c_cc[VTIME] = 0;
        tcsetattr(0, TCSANOW, &t);
        tty_ok = 1;
    }
    fcntl(0, F_SETFL, fcntl(0, F_GETFL) | O_NONBLOCK);
}

void input_shutdown(void)
{
    int i;
    for (i = 0; i < kbd_count; i++) {
        ioctl(kbd_fd[i], EVIOCGRAB, 0);
        close(kbd_fd[i]);
    }
    kbd_count = 0;
    if (tty_ok)
        tcsetattr(0, TCSANOW, &tty_saved);
}

static void tty_key(int k)
{
    pressed_next[k] = 1;
    tty_hold[k] = TTY_HOLD_TICKS;
}

static void poll_tty(void)
{
    unsigned char buf[64];
    int n, i;
    n = read(0, buf, sizeof(buf));
    if (n > 0) tty_seen = 1;
    for (i = 0; i < n; i++) {
        unsigned char c = buf[i];
        if ((c & 0xf0) == 0x80) {
            unsigned dirs = c & 15;
            int k;
            for (k = K_UP; k <= K_RIGHT; k++)
                if ((dirs & ~vm_dirs) & (1u << k)) pressed_next[k] = 1;
            vm_dirs = dirs;
            vm_tick = g_tick;
            continue;
        }
        if (c == 27) {
            if (i + 2 < n && (buf[i + 1] == '[' || buf[i + 1] == 'O')) {
                switch (buf[i + 2]) {
                case 'A': tty_key(K_UP); break;
                case 'B': tty_key(K_DOWN); break;
                case 'C': tty_key(K_RIGHT); break;
                case 'D': tty_key(K_LEFT); break;
                }
                i += 2;
            } else {
                tty_key(K_B);
            }
            continue;
        }
        switch (c) {
        case 'w': case 'W': tty_key(K_UP); break;
        case 's': case 'S': tty_key(K_DOWN); break;
        case 'a': case 'A': tty_key(K_LEFT); break;
        case 'd': case 'D': tty_key(K_RIGHT); break;
        case 'z': case 'Z': case ' ': case 'j': tty_key(K_A); break;
        case 'x': case 'X': case 'k': case 127: case 8: tty_key(K_B); break;
        case '\r': case '\n': tty_key(K_START); break;
        case 'p': case 'P': tty_key(K_SHOT); break;
        case 3: case 'Q': tty_key(K_QUIT); break;
        }
    }
}

static void poll_evdev(void)
{
    struct input_event ev[32];
    int i, j, n;
    for (i = 0; i < kbd_count; i++) {
        for (;;) {
            n = read(kbd_fd[i], ev, sizeof(ev));
            if (n < 0) {
                if (errno == ENODEV || errno == EIO) { drop_keyboard(i); i--; }
                break;
            }
            if (n < (int)sizeof(ev[0]))
                break;
            for (j = 0; j < n / (int)sizeof(ev[0]); j++) {
                int k;
                if (ev[j].type != EV_KEY || ev[j].code > KEY_MAX)
                    continue;
                code_down[ev[j].code] = ev[j].value != 0;
                k = map_code(ev[j].code);
                if (ev[j].value == 1) {
                    if (k >= 0) pressed_next[k] = 1;
                    if (ev[j].code == KEY_C &&
                        (code_down[KEY_LEFTCTRL] || code_down[KEY_RIGHTCTRL]))
                        pressed_next[K_QUIT] = 1;
                }
            }
        }
    }
}

void input_poll(void)
{
    int k;
    g_tick++;
    if (g_tick - vm_tick >= TICK_HZ / 2) vm_dirs = 0;
    for (k = 0; k < K_COUNT; k++) {
        pressed_next[k] = 0;
        if (tty_hold[k] > 0) tty_hold[k]--;
    }
    if (kbd_count == 0 && g_tick - last_scan > 90) {
        last_scan = g_tick;
        scan_keyboards();
    }
    poll_evdev();
    poll_tty();
    for (k = 0; k < K_COUNT; k++)
        pressed[k] = pressed_next[k];
}

int key_pressed(int k) { return pressed[k]; }

int key_held(int k)
{
    int c;
    if (k >= K_UP && k <= K_RIGHT && (vm_dirs & (1u << k))) return 1;
    if (pressed[k] || tty_hold[k] > 0)
        return 1;
    for (c = 0; c <= KEY_MAX && c < 256; c++)
        if (code_down[c] && map_code(c) == k)
            return 1;
    return 0;
}

int confirm_pressed(void) { return pressed[K_A] || pressed[K_START]; }
int input_keyboards(void) { return kbd_count + tty_seen; }

/* Benchmark scripts drive the minigames without a keyboard. */
void input_script(int k)
{
    int i;
    for (i = 0; i < K_COUNT; i++) pressed[i] = (i == k);
}
