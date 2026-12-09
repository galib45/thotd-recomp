/*
 * disc.h - a PC CD image (.cue + .bin): its tracks, its data files and its audio.
 *
 * The launcher's core. Plain C, no platform code, so the GUI, the Linux
 * AppImage, Windows and (later) Android and the web can all use it.
 *
 * A .cue names one .bin with every track in it (TRACK nn TYPE, INDEX 01
 * mm:ss:ff, 75 frames a second). Track 1 is the data track (MODE1/2352 or
 * MODE1/2048): an ISO 9660 file system holding the game's files. The other
 * tracks are CD audio: raw 2352-byte frames of 16-bit stereo 44.1 kHz PCM,
 * which is what the game plays as Music\TrackNN.
 */
#ifndef THOTD_DISC_H
#define THOTD_DISC_H

#include <stddef.h>
#include <stdint.h>

#define DISC_MAX_TRACKS 99
#define DISC_FRAME 2352u /* bytes per CD frame (raw) */

typedef struct {
    int number;     /* 1..99 */
    int audio;      /* 1: CD audio, 0: data */
    uint32_t start; /* first frame (INDEX 01) */
    uint32_t end;   /* one past the last frame */
} disc_track_t;

typedef struct {
    char bin[1024];          /* the .bin's path, from the .cue's folder */
    uint32_t bin_bytes;      /* its size */
    uint32_t frames;         /* its size in frames (bin_bytes / sector size of track 1) */
    int data_sector;         /* the data track's sector size: 2352 or 2048 */
    int data_offset;         /* where the 2048 user bytes start in one: 16 (2352) or 0 (2048) */
    int ntracks;
    disc_track_t track[DISC_MAX_TRACKS];
} disc_t;

/* What the launcher reports while it works: one line each. */
typedef void (*disc_log_fn)(void *ctx, const char *line);

/* Reads the .cue at `cue` and checks its .bin: the layout, the data track's
 * ISO 9660 signature. Returns 0 on success; otherwise -1 with a reason in err. */
int disc_open(const char *cue, disc_t *d, char *err, size_t errn);

/* Writes the data track's files into `dest` (lowercase names, the folders
 * kept, ISO ";1" version suffixes dropped). A file that already exists is kept
 * unless `force`. Returns the number of files written, or -1 on error. */
int disc_extract_data(const disc_t *d, const char *dest, int force,
                      disc_log_fn log, void *ctx, char *err, size_t errn);

/* Writes each audio track as `dest`\TrackNN.wav (NN two digits: the PC CD's
 * track numbers, which the game asks for): a 44-byte WAV header and the raw
 * frames. A file that already has the right size is kept unless `force`.
 * Returns the number of tracks written, or -1 on error. */
int disc_extract_audio(const disc_t *d, const char *dest, int force,
                       disc_log_fn log, void *ctx, char *err, size_t errn);

/* Makes every folder on the way to `path` (a file's folders included). 0 on success. */
int disc_mkdirs(const char *path);

#endif
