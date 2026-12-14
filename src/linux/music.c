/*
 * music.c - the CD music on Linux: a track's WAV played through its own SDL
 * audio device, separate from the sound effects (win32hle's dsound device).
 *
 * The whole track is read into memory when it starts (a track is at most
 * about 57 MB), so the audio callback never touches the disk. A track plays
 * once; stop() silences it at once.
 *
 * Android: SDL2 there plays through one device at a time, and win32hle's dsound
 * opens it first (a second open fails: "Audio device already open", the music was
 * silent). So no device is opened here: src/android/audio_mix.c gives the dsound
 * device a callback that runs dsound's mixer and then music_mix_into below.
 */
#include <SDL2/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cdmusic.h"
#include "win32hle.h"

#define WAV_HEADER 44

#ifndef __ANDROID__
static SDL_AudioDeviceID g_dev;
#endif
static uint8_t *g_buf;       /* the track's PCM, guarded by the device's lock */
static size_t g_len, g_pos;

#ifdef __ANDROID__
#include <pthread.h>
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;   /* g_buf, g_len, g_pos */
static int g_heard;                                           /* this track reached the mix (logged once) */
static void lock(void) { pthread_mutex_lock(&g_lock); }
static void unlock(void) { pthread_mutex_unlock(&g_lock); }
static int open_device(void) { return 0; }

/* Adds the playing track to `frames` frames of 16-bit stereo 44.1 kHz (the CD's own
 * format, and the one audio_mix.c asks the device for), clipped. From the audio thread. */
void music_mix_into(int16_t *out, int frames)
{
    lock();
    size_t left = g_pos < g_len ? (g_len - g_pos) / 4 : 0;
    size_t k = left < (size_t)frames ? left : (size_t)frames;
    const uint8_t *src = g_buf + g_pos;
    for (size_t i = 0; i < k * 2; i++) {
        int v = out[i] + (int16_t)(src[2 * i] | src[2 * i + 1] << 8);   /* WAV: little-endian */
        out[i] = (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
    }
    g_pos += k * 4;
    int first = k && !g_heard;
    if (first) g_heard = 1;
    unlock();
    if (first) fprintf(stderr, "[music] the track plays through the effects device\n");
}
#else
static void fill(void *ud, Uint8 *out, int n)
{
    (void)ud;
    size_t left = g_pos < g_len ? g_len - g_pos : 0;
    size_t k = left < (size_t)n ? left : (size_t)n;
    if (k) memcpy(out, g_buf + g_pos, k);
    if (k < (size_t)n) memset(out + k, 0, (size_t)n - k);   /* silence after the track's end */
    g_pos += k;
}

static void lock(void) { SDL_LockAudioDevice(g_dev); }
static void unlock(void) { SDL_UnlockAudioDevice(g_dev); }

static int open_device(void)
{
    SDL_AudioSpec want, have;
    if (g_dev) return 0;
    if (SDL_InitSubSystem(SDL_INIT_AUDIO) != 0) return -1;
    SDL_zero(want);
    want.freq = 44100;
    want.format = AUDIO_S16SYS;
    want.channels = 2;
    want.samples = 2048;
    want.callback = fill;
    g_dev = SDL_OpenAudioDevice(NULL, 0, &want, &have, 0);
    if (!g_dev) {
        fprintf(stderr, "[music] no audio device: %s (the music is silent)\n", SDL_GetError());
        return -1;
    }
    SDL_PauseAudioDevice(g_dev, 0);
    return 0;
}
#endif

static int music_start(const char *path)
{
    FILE *f;
    long bytes;
    uint8_t *pcm;
    if (open_device() != 0) return -1;
    f = fopen(path, "rb");
    if (!f) return -1;
    bytes = fseek(f, 0, SEEK_END) == 0 ? ftell(f) : -1;
    if (bytes <= WAV_HEADER || fseek(f, WAV_HEADER, SEEK_SET) != 0) { fclose(f); return -1; }
    pcm = malloc((size_t)bytes - WAV_HEADER);
    if (!pcm || fread(pcm, 1, (size_t)bytes - WAV_HEADER, f) != (size_t)bytes - WAV_HEADER) {
        free(pcm);
        fclose(f);
        return -1;
    }
    fclose(f);
    lock();
    free(g_buf);
    g_buf = pcm;
    g_len = (size_t)bytes - WAV_HEADER;
    g_pos = 0;
#ifdef __ANDROID__
    g_heard = 0;
#endif
    unlock();
    return 0;
}

static void music_stop(void)
{
#ifndef __ANDROID__
    if (!g_dev) return;
#endif
    lock();
    g_pos = g_len = 0;
    unlock();
}

static uint32_t now_ms(void) { return SDL_GetTicks(); }

/* The host's CD audio, for cdmusic_bind. */
const cdmusic_host_t *linux_music_host(void)
{
    static const cdmusic_host_t h = { music_start, music_stop, now_ms };
    return &h;
}

/* The auxiliary devices (auxGetNumDevs and friends): the game asks for the CD
 * audio's volume through them. One device, with no volume control here: the
 * answers Windows gives a machine with one. Without them the game's CD check
 * stops the host ("unimplemented import"). */
static void aux_get_num_devs(void) { RET(1, 0); }
static void aux_get_dev_caps(void) {                    /* (id, AUXCAPS*, size) */
    if (APTR(1) && A32(2) <= 64) memset(APTR(1), 0, A32(2));
    RET(0, 3);
}
static void aux_get_volume(void) {                      /* (id, DWORD *volume) */
    if (A32(1)) MEM32(A32(1)) = 0xFFFFFFFFu;
    RET(0, 2);
}
static void aux_set_volume(void) { RET(0, 2); }         /* (id, volume) */

/* mciSendStringA(cmd, ret, retn, callback): the game's CD commands go to cdmusic.
 * Registered before recomp_host_init() via linux_register_shims() (host_shims.c). */
static void mci_send_string_a(void) {
    const char *cmd = (const char *)APTR(0);
    char *ret = (char *)APTR(1);
    uint32_t retn = A32(2);
    RET(cdmusic_command(cmd, ret, retn), 4);
}

const win32hle_shim music_shims[] = {
    { "auxGetNumDevs",  aux_get_num_devs },
    { "auxGetDevCapsA", aux_get_dev_caps },
    { "auxGetVolume",   aux_get_volume },
    { "auxSetVolume",   aux_set_volume },
    { "mciSendStringA", mci_send_string_a },
    { NULL, NULL }
};
