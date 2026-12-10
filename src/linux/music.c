/*
 * music.c - the CD music on Linux: a track's WAV played through its own SDL
 * audio device, separate from the sound effects (win32hle's dsound device).
 *
 * The whole track is read into memory when it starts (a track is at most
 * about 57 MB), so the audio callback never touches the disk. A track plays
 * once; stop() silences it at once.
 */
#include <SDL2/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cdmusic.h"
#include "win32hle.h"

#define WAV_HEADER 44

static SDL_AudioDeviceID g_dev;
static uint8_t *g_buf;       /* the track's PCM, guarded by the device's lock */
static size_t g_len, g_pos;

static void fill(void *ud, Uint8 *out, int n)
{
    (void)ud;
    size_t left = g_pos < g_len ? g_len - g_pos : 0;
    size_t k = left < (size_t)n ? left : (size_t)n;
    if (k) memcpy(out, g_buf + g_pos, k);
    if (k < (size_t)n) memset(out + k, 0, (size_t)n - k);   /* silence after the track's end */
    g_pos += k;
}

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
    SDL_LockAudioDevice(g_dev);
    free(g_buf);
    g_buf = pcm;
    g_len = (size_t)bytes - WAV_HEADER;
    g_pos = 0;
    SDL_UnlockAudioDevice(g_dev);
    return 0;
}

static void music_stop(void)
{
    if (!g_dev) return;
    SDL_LockAudioDevice(g_dev);
    g_pos = g_len = 0;
    SDL_UnlockAudioDevice(g_dev);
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
