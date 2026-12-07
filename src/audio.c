/* 12 kHz software mixer, using the sample rate from the ENEB454 audio lab.
 * The worker owns the output device. Game updates only queue sound events. */
#define _GNU_SOURCE
#include "game.h"
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <pthread.h>
#include <signal.h>
#include <sys/stat.h>
#include <time.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

#define RATE 12000
#define BLOCK 96

#define MS(x) ((x) * RATE / 1000)
#define PI 3.14159265f

static const int duration[NUM_SOUNDS] = {
    [SND_KICK] = MS(135),   [SND_CROWD] = MS(1300), [SND_RACKET] = MS(80),
    [SND_NET] = MS(270),    [SND_START] = MS(420),  [SND_WHISTLE] = MS(650),
    [SND_BEEP] = MS(120),   [SND_GO] = MS(450),     [SND_BOUNCE] = MS(90),
    [SND_RIM] = MS(420),    [SND_GROAN] = MS(1100), [SND_CATCH] = MS(170),
    [SND_STEP] = MS(45),    [SND_SWING] = MS(170),  [SND_DIVE] = MS(330),
    [SND_POINT] = MS(340),  [SND_WIN] = MS(1500),   [SND_LOSE] = MS(1500),
    [SND_SELECT] = MS(60),  [SND_POST] = MS(650),   [SND_FOUL] = MS(420),
};
/* Table sine: the board's ARM must mix 12,000 samples a second next to the
 * game loop, and a libm sinf() per voice per sample is too slow there. */
#define SINE_BITS 12
#define SINE_N (1 << SINE_BITS)
static float sine_table[SINE_N];
static void sine_init(void)
{
    int i;
    if (sine_table[SINE_N / 4] != 0) return;
    for (i = 0; i < SINE_N; i++) sine_table[i] = (float)sin(6.283185307179586 * i / SINE_N);
}
static inline float fsin(float radians)
{
    return sine_table[(int)(radians * (SINE_N / 6.28318531f)) & (SINE_N - 1)];
}

static int left[NUM_SOUNDS], beat, sample;
static uint32_t noise_state = 1;
static float filtered, bright;
static int music, requested_music = MUS_TOWN;
static unsigned pending;
static int stopping, started;
static pthread_t thread;
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;

/* ---------------------------------------------------------------- music
 * Each theme is a small step sequencer: a lead voice, a bass voice and a
 * drum line. Drum letters: k kick, s snare, h hat, K kick+hat, S snare+hat. */
enum { A2 = 110, C3 = 131, D3 = 147, E3 = 165, F3 = 175, G3 = 196, A3 = 220,
       C4 = 262, D4 = 294, E4 = 330, F4 = 349, G4 = 392, A4 = 440, B4 = 494,
       C5 = 523, D5 = 587, E5 = 659, F5 = 698, G5 = 784, A5 = 880, G2 = 98, F2 = 87 };

typedef struct {
    int step, steps;
    const short *lead, *bass;
    const char *drums;
    float lead_amp, h2, h3, bass_amp, fifth, drum_amp;
    int pluck;
} Theme;

static const short town_lead[16] = { G4,B4,D5,0, C5,B4,A4,0, G4,A4,B4,D5, C5,A4,G4,0 };
static const short town_bass[16] = { G3,G3,G3,G3, C3,C3,C3,C3, E3,E3,E3,E3, D3,D3,D3,D3 };
/* Rising brass call in C, answered by a lower horn over moving roots. */
static const short hall_lead[32] = { G4,0,G4,C5, E5,E5,D5,C5, A4,C5,F5,E5, D5,G4,B4,D5,
                                     C5,0,E5,G5, A5,G5,F5,E5, D5,B4,G4,B4, C5,E5,G5,0 };
static const short hall_bass[32] = { C3,C3,C3,C3, C3,C3,C3,C3, F3,F3,F3,F3, G3,G3,G3,G3,
                                     C3,C3,C3,C3, F3,F3,F3,F3, G3,G3,G3,G3, C3,C3,C3,C3 };
/* Terrace chant over stomp-stomp-clap. */
static const short soccer_lead[16] = { G4,G4,E4,0, G4,G4,E4,0, A4,G4,F4,E4, D4,E4,C4,0 };
static const short soccer_bass[16] = { C3,C3,C3,C3, C3,C3,C3,C3, F3,F3,F3,F3, G3,G3,C3,C3 };
/* Plucked groove with a bouncing bass for the gym. */
static const short hoops_lead[16] = { 0,A4,0,C5, D5,0,C5,A4, 0,G4,0,A4, C5,0,0,0 };
static const short hoops_bass[16] = { A2,0,A2,A3, 0,C3,D3,0, A2,0,A2,0, G2,0,C3,0 };
/* Light marimba for the racket club. */
static const short tennis_lead[16] = { C5,0,E5,G5, 0,E5,D5,0, C5,0,A4,G4, 0,A4,C5,0 };
static const short tennis_bass[16] = { C3,C3,C3,C3, F3,F3,F3,F3, A3,A3,A3,A3, G3,G3,G3,G3 };
/* Driving minor riff for the sprint. */
static const short dash_lead[16] = { A4,0,A4,C5, 0,A4,E5,D5, C5,0,A4,0, G4,A4,0,0 };
static const short dash_bass[16] = { A2,A2,A3,A2, A2,A2,A3,A2, F2,F2,F3,F2, G2,G2,G3,G2 };

static const Theme themes[NUM_MUSIC] = {
    [MUS_TOWN]   = { 3000, 16, town_lead, town_bass, "K.h.h.h.K.h.h.h.", 1250, .25f, 0, 820, 0, .35f, 0 },
    [MUS_HALL]   = { 2700, 32, hall_lead, hall_bass, "k...k...k...k.s.k...k...k...k.ss", 1900, .27f, .14f, 520, .8f, .6f, 0 },
    [MUS_SOCCER] = { 2400, 16, soccer_lead, soccer_bass, "K.k.S...K.k.S...", 1000, .5f, .3f, 700, .6f, .55f, 0 },
    [MUS_HOOPS]  = { 2000, 16, hoops_lead, hoops_bass, "K.h.S.hKh.K.S.h.", 1300, .2f, .1f, 950, 0, .5f, 1 },
    [MUS_TENNIS] = { 3300, 16, tennis_lead, tennis_bass, "h...h...h...h.h.", 1800, .1f, .25f, 800, 0, .3f, 1 },
    [MUS_DASH]   = { 1700, 16, dash_lead, dash_bass, "K.h.S.h.K.K.S.hh", 900, .6f, .4f, 900, 0, .55f, 0 },
};

static float music_sample(float noise)
{
    const Theme *m = &themes[music];
    float t = (float)sample / RATE, x = (float)sample / m->step, value = 0, e;
    int lead = m->lead[beat], bass = m->bass[beat];
    char d = m->drums[beat];
    if (lead) {
        float ph = 2 * PI * lead * t;
        e = x * 12 < 1 ? x * 12 : 1;
        e *= m->pluck ? (1 - x) * (1 - x) : 1 - x * x;
        float v = fsin(ph);
        if (m->h2 != 0) v += m->h2 * fsin(2 * ph);
        if (m->h3 != 0) v += m->h3 * fsin(3 * ph);
        value += e * m->lead_amp * v;
    }
    if (bass) {
        float ph = 2 * PI * bass * t;
        e = (x * 20 < 1 ? x * 20 : 1) * (1 - x);
        float v = fsin(ph) + .3f * fsin(2 * ph);
        if (m->fifth != 0) v += m->fifth * fsin(1.5f * ph);
        value += e * m->bass_amp * v;
    }
    if (d == 'k' || d == 'K') {
        float k = 1 - t / .12f;
        if (k > 0) value += m->drum_amp * k * k * 6000 * fsin(2 * PI * (120 - 230 * t) * t);
    }
    if (d == 's' || d == 'S') {
        float k = 1 - t / .13f;
        if (k > 0) value += m->drum_amp * k * k * (3800 * noise + 1400 * fsin(2 * PI * 190 * t));
    }
    if (d == 'h' || d == 'K' || d == 'S') {
        float k = 1 - t / .035f;
        if (k > 0) value += m->drum_amp * k * 2600 * (noise - bright);
    }
    return value;
}

/* ------------------------------------------------------------ effects */
static float whistle(float age, float env, float noise)
{
    /* Pea whistle: a bright tone warbled by the rattling pea, plus breath. */
    float warble = fsin(2 * PI * 31 * age);
    return env * ((3800 + 1500 * warble) * fsin(2 * PI * 2900 * age + 2.2f * warble)
                  + 900 * (noise - bright));
}

static float note_env(float local, float len)
{
    float x = local / len;
    if (x < 0 || x > 1) return 0;
    return (x * 25 < 1 ? x * 25 : 1) * (1 - x);
}

static float effect(int i, float age, float e, float noise)
{
    float x = 1 - e, band = bright - filtered, f, n;
    switch (i) {
    case SND_KICK:   return e*e * (6500*fsin(2*PI*(130-260*age)*age) + 1600*noise);
    case SND_CROWD:  return fsin(PI*e) * (14000*filtered + 850*fsin(2*PI*(720+40*age)*age)
                                         + 700*fsin(2*PI*(430+25*fsin(2*PI*4*age))*age));
    case SND_RACKET: return e*e*e * (6100*fsin(2*PI*485*age) + 4300*noise);
    case SND_NET:    return e*e * (5600*noise - 4600*filtered);
    case SND_START:  return e*e*e*e * 16000*noise + e*e * 5000*fsin(2*PI*(90-60*age)*age);
    case SND_WHISTLE:
        return whistle(age, (x*30 < 1 ? x*30 : 1) * (e*10 < 1 ? e*10 : 1), noise);
    case SND_FOUL:   /* two sharp blasts */
        return whistle(age, (x < .38f || x > .5f) ? (e*10 < 1 ? e*10 : 1) : 0, noise);
    case SND_BEEP:   return (e*20 < 1 ? e*20 : 1) * 4800*fsin(2*PI*880*age);
    case SND_GO:     return (e*5 < 1 ? e*5 : 1) * (4800*fsin(2*PI*1320*age) + 1200*fsin(2*PI*660*age));
    case SND_BOUNCE: return e*e*e * (7000*fsin(2*PI*(190-320*age)*age) + 1500*filtered);
    case SND_RIM:    return e*e * (3400*fsin(2*PI*520*age) + 2400*fsin(2*PI*1240*age)
                                  + 1500*fsin(2*PI*1975*age)) + e*e*e*e*3000*noise;
    case SND_POST:   return e*e * (4200*fsin(2*PI*310*age) + 2600*fsin(2*PI*760*age)
                                  + 1600*fsin(2*PI*1190*age)) + e*e*e*e*4000*noise;
    case SND_GROAN:  return fsin(PI*e) * (11000*filtered + 1800*fsin(2*PI*(330-70*age)*age)
                                         + 1100*fsin(2*PI*(250-50*age)*age));
    case SND_CATCH:  return e*e * (6000*fsin(2*PI*(210-260*age)*age) + 6000*filtered);
    case SND_STEP:   return e*e * (9000*filtered + 4000*fsin(2*PI*95*age));
    case SND_SWING:  return fsin(PI*e) * 12000*band;
    case SND_DIVE:
        f = fsin(PI*(x < .7f ? x/.7f : 1)) * 11000*band;
        if (x > .68f) { n = 1 - (x - .68f) / .32f; f += n*n * (6500*fsin(2*PI*85*age) + 6000*filtered); }
        return f;
    case SND_POINT: {
        float l = age < .1f ? age : age - .1f;
        f = age < .1f ? E5 : A5;
        n = note_env(l, age < .1f ? .1f : .24f);
        return n * 4600 * (fsin(2*PI*f*l) + .3f*fsin(4*PI*f*l)); }
    case SND_WIN: {
        static const short arp[4] = { C5, E5, G5, 1047 };
        int k = (int)(age / .11f);
        if (k < 4) {
            float l = age - k * .11f;
            return note_env(l, .11f) * 5200 * (fsin(2*PI*arp[k]*l) + .33f*fsin(6*PI*arp[k]*l));
        }
        f = age - .44f; n = note_env(f, 1.06f);
        return n * 2400 * (fsin(2*PI*C5*f) + fsin(2*PI*E5*f) + fsin(2*PI*G5*f) + fsin(2*PI*1047*f)); }
    case SND_LOSE: {
        static const short sad[4] = { G4, 370, F4, E4 };
        int k = (int)(age / .3f);
        float l = age - (k < 3 ? k : 3) * .3f, len = k < 3 ? .3f : .6f;
        if (k > 3) k = 3;
        f = sad[k] * (k == 3 ? 1 + .02f * fsin(2*PI*6*l) : 1);
        n = note_env(l, len);
        return n * 4200 * (fsin(2*PI*f*l) + .5f*fsin(4*PI*f*l) + .3f*fsin(6*PI*f*l)); }
    case SND_SELECT: return e*e * 4200*fsin(2*PI*1180*age);
    }
    return 0;
}

static int16_t mix_sample(void)
{
    int i, ducked = left[SND_WIN] || left[SND_LOSE];
    float value = 0;
    noise_state = noise_state * 1664525u + 1013904223u;
    float noise = (int)(noise_state >> 16) / 32768.0f - 1;
    filtered += 0.13f * (noise - filtered);
    bright += 0.5f * (noise - bright);
    if (music != MUS_NONE) {
        value = music_sample(noise) * (ducked ? .3f : 1);
        if (++sample >= themes[music].step) { sample = 0; beat = (beat + 1) % themes[music].steps; }
    }
    for (i = 0; i < NUM_SOUNDS; i++) {
        if (!left[i]) continue;
        float age = (float)(duration[i] - left[i]) / RATE;
        float e = (float)left[i]-- / duration[i];
        value += effect(i, age, e, noise);
    }
    if (value > 32767) value = 32767;
    if (value < -32768) value = -32768;
    return (int16_t)value;
}

/* Linux PCM via the runtime ALSA library on the board image. */
typedef struct _snd_pcm snd_pcm_t;
static void *stream_audio(void *arg)
{
    const char *device = arg;
    void *lib = NULL, *page = MAP_FAILED;
    volatile uint32_t *audio = NULL;
    snd_pcm_t *pcm = NULL;
    int (*pcm_open)(snd_pcm_t **,const char *,int,int) = NULL;
    int (*params)(snd_pcm_t *,int,int,unsigned,unsigned,int,unsigned) = NULL;
    long (*write_frames)(snd_pcm_t *,const void *,unsigned long) = NULL;
    int (*recover)(snd_pcm_t *,int,int) = NULL;
    int (*pcm_close)(snd_pcm_t *) = NULL;
    int i, fifo = -1, offset = BLOCK, idle = 0, slow_warned = 0;
    int16_t buf[BLOCK];
    struct timespec next_block = {0, 0};

    if (!strncmp(device, "pipe:", 5)) {
        /* The VM launcher reads this private pipe and plays PCM on the PC. */
        struct stat info;
        sigset_t mask;
        sigemptyset(&mask);
        sigaddset(&mask, SIGPIPE);
        pthread_sigmask(SIG_BLOCK, &mask, NULL);
        for (i = 0; i < 100; i++) {
            fifo = open(device + 5, O_WRONLY | O_NONBLOCK | O_NOFOLLOW);
            if (fifo >= 0 || errno != ENXIO) break;
            usleep(20000);
        }
        if (fifo < 0 || fstat(fifo, &info) || !S_ISFIFO(info.st_mode)) goto fail;
    } else if (!strcmp(device, "lab-fifo")) {
        /* Explicit opt-in for a loaded design containing the lab Audio Core. */
        int fd = open("/dev/mem", O_RDWR | O_SYNC);
        if (fd < 0) goto fail;
        page = mmap(NULL,4096,PROT_READ|PROT_WRITE,MAP_SHARED,fd,0xff203000u);
        close(fd);
        if (page == MAP_FAILED) goto fail;
        audio = (volatile uint32_t *)((char *)page + 0x40);
    } else {
        lib = dlopen("libasound.so.2",RTLD_NOW);
        if (!lib) goto fail;
        pcm_open = dlsym(lib,"snd_pcm_open");
        params = dlsym(lib,"snd_pcm_set_params");
        write_frames = dlsym(lib,"snd_pcm_writei");
        recover = dlsym(lib,"snd_pcm_recover");
        pcm_close = dlsym(lib,"snd_pcm_close");
        if (!pcm_open || !params || !write_frames || !recover || !pcm_close) goto fail;
        /* Playback, nonblocking, S16_LE, interleaved, mono, 40 ms latency. */
        if (pcm_open(&pcm,device,0,1) < 0) goto fail;
        if (params(pcm,2,3,1,RATE,1,40000) < 0) goto fail;
    }
    for (;;) {
        pthread_mutex_lock(&lock);
        int stop = stopping;
        if (offset == BLOCK) {
            if (music != requested_music) {
                music = requested_music; beat = sample = 0;
            }
            for (i = 0; i < NUM_SOUNDS; i++)
                if (pending & (1u << i)) left[i] = duration[i];
            pending = 0;
        }
        pthread_mutex_unlock(&lock);
        if (stop) break;
        if (offset == BLOCK) {
            struct timespec t0, t1;
            clock_gettime(CLOCK_MONOTONIC, &t0);
            for (i = 0; i < BLOCK; i++) buf[i] = mix_sample();
            offset = 0;
            clock_gettime(CLOCK_MONOTONIC, &t1);
            /* One block is 8 ms of sound. Say so once if mixing it took longer. */
            if (!slow_warned && (t1.tv_sec - t0.tv_sec) * 1000000000L + t1.tv_nsec - t0.tv_nsec
                    > 1000000000L / RATE * BLOCK) {
                slow_warned = 1;
                fprintf(stderr, "Audio mixer is slower than real time; sound will break up.\r\n");
            }
        }
        int count = BLOCK - offset;
        if (fifo >= 0) {
            /* One block is smaller than PIPE_BUF: write succeeds in full or retries. */
            int written = (int)write(fifo, buf + offset, count * sizeof(*buf));
            if (written < 0 && (errno == EAGAIN || errno == EINTR)) count = 0;
            else if (written < 0) goto fail;
            else {
                struct timespec now;
                count = written / (int)sizeof(*buf);
                clock_gettime(CLOCK_MONOTONIC, &now);
                if (next_block.tv_sec < now.tv_sec - 1 ||
                    (now.tv_sec-next_block.tv_sec)*1000000000L + now.tv_nsec-next_block.tv_nsec > 40000000L)
                    next_block = now;
                next_block.tv_nsec += count * (1000000000L / RATE);
                if (next_block.tv_nsec >= 1000000000L) {
                    next_block.tv_sec++;
                    next_block.tv_nsec -= 1000000000L;
                }
                clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &next_block, NULL);
            }
        } else if (audio) {
            uint32_t space = audio[1];
            int l = space >> 24, r = (space >> 16) & 255;
            if (count > l) count = l;
            if (count > r) count = r;
            for (i = 0; i < count; i++) {
                uint32_t v = (uint32_t)(uint16_t)buf[offset+i] << 16;
                audio[2] = v;
                audio[3] = v;
            }
        } else {
            count = (int)write_frames(pcm,buf+offset,count);
            if (count == -EAGAIN || count == -EINTR) count = 0;
            if (count < 0) {
                if (recover(pcm,count,1) < 0) goto fail;
                count = 0;
            }
        }
        if (count) { offset += count; idle = 0; }
        else {
            if (++idle > 3000) goto fail;
            usleep(1000);
        }
    }
    goto close_device;
fail:
    fprintf(stderr,"Audio output '%s' unavailable. Continuing silently.\n",device);
close_device:
    if (pcm && pcm_close) pcm_close(pcm);
    if (lib) dlclose(lib);
    if (fifo >= 0) close(fifo);
    if (page != MAP_FAILED) munmap(page,4096);
    return NULL;
}

void audio_start(void)
{
    const char *device = getenv("CHAMPION_AUDIO");
    if (!device || !*device) device = "default";
    if (!strcmp(device,"off")) return;
    sine_init();
    started = pthread_create(&thread,NULL,stream_audio,(void *)device) == 0;
    if (!started) fprintf(stderr,"Could not start audio worker.\n");
}

void audio_music(int theme)
{
    if (theme < 0 || theme >= NUM_MUSIC) theme = MUS_NONE;
    pthread_mutex_lock(&lock);
    requested_music = theme;
    pthread_mutex_unlock(&lock);
}

void audio_hall_theme(int enabled)
{
    audio_music(enabled ? MUS_HALL : MUS_TOWN);
}

void audio_play(int sound)
{
    if (!started || sound < 0 || sound >= NUM_SOUNDS) return;
    pthread_mutex_lock(&lock);
    pending |= 1u << sound;
    pthread_mutex_unlock(&lock);
}

void audio_stop(void)
{
    if (!started) return;
    pthread_mutex_lock(&lock);
    stopping = 1;
    pthread_mutex_unlock(&lock);
    pthread_join(thread,NULL);
    started = 0;
}

/* The board is little-endian. Render the same mixer without touching video
 * or audio hardware so the lab WAV can be checked on a separate machine. */
int audio_preview(void)
{
    /* One second of the town theme, then every effect in turn, then two
     * seconds of each game theme. */
    const int fx_gap = RATE * 3 / 4, fx_end = RATE + NUM_SOUNDS * fx_gap + RATE;
    const int themes_from = fx_end, per_theme = RATE * 2;
    uint32_t total = themes_from + (NUM_MUSIC - 2) * per_theme;
    uint32_t bytes = total * 2, riff = bytes + 36;
    uint32_t fmt_size = 16, rate = RATE, byte_rate = RATE * 2;
    uint16_t mono = 1, align = 2, bits = 16;
    fwrite("RIFF",1,4,stdout); fwrite(&riff,4,1,stdout);
    fwrite("WAVEfmt ",1,8,stdout); fwrite(&fmt_size,4,1,stdout);
    fwrite(&mono,2,1,stdout); fwrite(&mono,2,1,stdout);
    fwrite(&rate,4,1,stdout); fwrite(&byte_rate,4,1,stdout);
    fwrite(&align,2,1,stdout); fwrite(&bits,2,1,stdout);
    fwrite("data",1,4,stdout); fwrite(&bytes,4,1,stdout);
    sine_init();
    music = MUS_TOWN;
    for (uint32_t i = 0; i < total; i++) {
        if (i == (uint32_t)RATE) music = MUS_NONE;
        if (i >= (uint32_t)RATE && i < (uint32_t)(RATE + NUM_SOUNDS * fx_gap) && (i - RATE) % fx_gap == 0) {
            int cue = (i - RATE) / fx_gap;
            left[cue] = duration[cue];
        }
        if (i >= (uint32_t)themes_from && (i - themes_from) % per_theme == 0) {
            music = MUS_TOWN + 1 + (i - themes_from) / per_theme;
            if (music >= NUM_MUSIC) music = MUS_NONE;
            beat = sample = 0;
        }
        int16_t v = mix_sample();
        if (fwrite(&v,2,1,stdout) != 1) return 1;
    }
    return fflush(stdout) != 0;
}
