/*
 * cdmusic.h - the game's CD audio, played from files.
 *
 * The 1998 PC game plays its music from the CD: it sends MCI command strings
 * ("play cdaudio from 2 to 3", "status cdaudio mode", ...). The launcher
 * extracts the CD's audio tracks as Music\TrackNN.wav (44-byte WAV header and
 * the raw 16-bit stereo 44.1 kHz frames). This module answers those command
 * strings the way a CD drive would, and plays track NN's file through the host.
 *
 * Track 1 is the data track (no music); the music is tracks 2..N. A track
 * plays once and then reports "stopped": the game asks for it again when it
 * wants it to loop, as it does on a real CD.
 */
#ifndef THOTD_CDMUSIC_H
#define THOTD_CDMUSIC_H

#include <stddef.h>
#include <stdint.h>

/* What the host provides. start() plays a WAV file once from its beginning
 * (0 on success); stop() ends whatever is playing; now_ms() is a clock in
 * milliseconds. The module times the track itself from the file's length. */
typedef struct {
    int (*start)(const char *wav_path);
    void (*stop)(void);
    uint32_t (*now_ms)(void);
} cdmusic_host_t;

/* Binds the host and the folder that holds Track01.wav .. Track99.wav. */
void cdmusic_bind(const cdmusic_host_t *host, const char *music_dir);

/* One MCI command string. The answer (if the command asks for one) goes to
 * `ret` (at most retn bytes, NUL-terminated). Returns the MCI error code: 0
 * for success, 263 (MCIERR_UNRECOGNIZED_COMMAND) for a command not handled. A
 * track with no file is silence, not an error: the game carries on. */
uint32_t cdmusic_command(const char *cmd, char *ret, size_t retn);

#endif
