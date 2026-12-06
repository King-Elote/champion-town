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
#define TAU 6.28318530718f

static const int duration[NUM_SOUNDS] = { 1600, 15600, 920, 3200, 2400 };
static int left[NUM_SOUNDS], beat, sample;
static uint32_t noise_state = 1;
static float filtered;
static int hall_music, requested_hall;
static unsigned pending;
static int stopping, started;
static pthread_t thread;
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;

static int16_t mix_sample(void)
{
    static const int melody[] = { 392,494,587,0,523,494,440,0,392,440,494,587,523,440,392,0 };
    static const int bass[] = { 196,131,165,147 };
    /* Rising brass call in C, answered by a lower horn over moving roots. */
    static const int fanfare[] = {392,0,392,523,659,659,587,523,440,523,698,659,587,392,494,587,
                                  523,0,659,784,880,784,698,659,587,494,392,494,523,659,784,0};
    static const int roots[] = {131,131,175,196,131,175,196,131};
    int beat_len = hall_music ? 2700 : 3000;
    float t = (float)sample / RATE;
    float envelope = sinf(3.14159f * sample / beat_len);
    float value;
    if (hall_music) {
        float phase = TAU * fanfare[beat] * t;
        float root = TAU * roots[beat / 4] * t;
        value = envelope * (1900*sinf(phase) + 520*sinf(2*phase) + 260*sinf(3*phase)
                            + 520*sinf(root) + 420*sinf(1.5f*root));
    } else value = envelope * (1250 * sinf(TAU * melody[beat] * t)
                            + 820 * sinf(TAU * bass[beat / 4] * t));
    int i;
    noise_state = noise_state * 1664525u + 1013904223u;
    float noise = (int)(noise_state >> 16) / 32768.0f - 1;
    filtered += 0.13f * (noise - filtered);
    for (i = 0; i < NUM_SOUNDS; i++) {
        if (!left[i]) continue;
        float age = (float)(duration[i] - left[i]) / RATE;
        float e = (float)left[i]-- / duration[i];
        switch (i) {
        case SND_KICK:   value += e*e * (6500*sinf(TAU*(130-260*age)*age) + 1600*noise); break;
        case SND_CROWD:  value += sinf(3.14159f*e) * (14000*filtered + 850*sinf(TAU*(720+40*age)*age)); break;
        case SND_RACKET: value += e*e*e * (6100*sinf(TAU*485*age) + 4300*noise); break;
        case SND_NET:    value += e*e * (5600*noise - 4600*filtered); break;
        case SND_START:  value += 4200 * sinf(3.14159f*e) * sinf(TAU*920*age); break;
        }
    }
    if (++sample == beat_len) { sample = 0; beat = (beat + 1) % (hall_music ? 32 : 16); }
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
    int i, fifo = -1, offset = BLOCK, idle = 0;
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
            if (hall_music != requested_hall) {
                hall_music = requested_hall; beat = sample = 0;
            }
            for (i = 0; i < NUM_SOUNDS; i++)
                if (pending & (1u << i)) left[i] = duration[i];
            pending = 0;
        }
        pthread_mutex_unlock(&lock);
        if (stop) break;
        if (offset == BLOCK) {
            for (i = 0; i < BLOCK; i++) buf[i] = mix_sample();
            offset = 0;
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
    started = pthread_create(&thread,NULL,stream_audio,(void *)device) == 0;
    if (!started) fprintf(stderr,"Could not start audio worker.\n");
}

void audio_hall_theme(int enabled)
{
    pthread_mutex_lock(&lock);
    requested_hall = enabled;
    pthread_mutex_unlock(&lock);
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
    uint32_t bytes = RATE * 2 * 8, riff = bytes + 36;
    uint32_t fmt_size = 16, rate = RATE, byte_rate = RATE * 2;
    uint16_t mono = 1, align = 2, bits = 16;
    fwrite("RIFF",1,4,stdout); fwrite(&riff,4,1,stdout);
    fwrite("WAVEfmt ",1,8,stdout); fwrite(&fmt_size,4,1,stdout);
    fwrite(&mono,2,1,stdout); fwrite(&mono,2,1,stdout);
    fwrite(&rate,4,1,stdout); fwrite(&byte_rate,4,1,stdout);
    fwrite(&align,2,1,stdout); fwrite(&bits,2,1,stdout);
    fwrite("data",1,4,stdout); fwrite(&bytes,4,1,stdout);
    for (unsigned i = 0; i < bytes / 2; i++) {
        static const int cues[] = { SND_KICK,SND_CROWD,SND_RACKET,SND_RACKET,SND_NET,SND_START };
        if (i >= RATE && i < 7u*RATE && i % RATE == 0) {
            int cue = cues[i/RATE-1];
            left[cue] = duration[cue];
        }
        int16_t v = mix_sample();
        if (fwrite(&v,2,1,stdout) != 1) return 1;
    }
    return fflush(stdout) != 0;
}
