/*
 * audio_mix.c - one audio device for the sound effects and the CD music (Android).
 *
 * SDL2 on Android plays through one device at a time. win32hle's dsound opens it (16-bit
 * stereo 44.1 kHz, with its mixer as the callback); music.c's own device then failed and
 * the music was silent. libmain.so is linked with -Wl,--wrap=SDL_OpenAudioDevice
 * (CMakeLists.txt), so that open comes here: the device is opened with a callback that runs
 * dsound's mixer and then adds the CD track (music_mix_into, src/linux/music.c). pcrecomp
 * is not changed.
 */
#include <SDL2/SDL.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

void music_mix_into(int16_t *out, int frames);   /* src/linux/music.c (Android) */

SDL_AudioDeviceID __real_SDL_OpenAudioDevice(const char *device, int iscapture, const SDL_AudioSpec *desired,
                                             SDL_AudioSpec *obtained, int allowed_changes);

static SDL_AudioCallback g_effects;
static void *g_effects_ud;

static void effects_and_music(void *ud, Uint8 *stream, int len)
{
    (void)ud;
    if (g_effects) g_effects(g_effects_ud, stream, len);
    else memset(stream, 0, (size_t)len);
    music_mix_into((int16_t *)stream, len / 4);
}

SDL_AudioDeviceID __wrap_SDL_OpenAudioDevice(const char *device, int iscapture, const SDL_AudioSpec *desired,
                                             SDL_AudioSpec *obtained, int allowed_changes)
{
    /* Only a playback device in the CD's own format can carry the music as it is. */
    if (iscapture || !desired || !desired->callback || desired->format != AUDIO_S16SYS ||
        desired->channels != 2 || desired->freq != 44100)
        return __real_SDL_OpenAudioDevice(device, iscapture, desired, obtained, allowed_changes);
    SDL_AudioSpec want = *desired;
    g_effects = desired->callback;
    g_effects_ud = desired->userdata;
    want.callback = effects_and_music;
    want.userdata = NULL;
    /* No changes allowed: SDL converts, so the callback always sees 16-bit stereo 44.1 kHz. */
    SDL_AudioDeviceID id = __real_SDL_OpenAudioDevice(device, 0, &want, obtained, 0);
    if (id) fprintf(stderr, "[audio] the effects device also plays the CD music\n");
    return id;
}
