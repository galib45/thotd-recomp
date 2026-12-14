/*
 * disc.c - reads a PC CD image (.cue + .bin): see disc.h.
 *
 * Nothing here writes outside the destination folders the caller gives, and
 * nothing is written at all unless the caller asks (the launcher's game
 * folder). A name from the disc that would leave its folder is refused.
 */
#if !defined(_WIN32)
#define _POSIX_C_SOURCE 200809L
#define _FILE_OFFSET_BITS 64
#endif

#include "disc.h"

#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(_WIN32)
#include <direct.h>
#include <sys/types.h>
#include <sys/stat.h>
#define fseek64 _fseeki64
#define ftell64 _ftelli64
#define mkdir_one(p) _mkdir(p)
#else
#include <sys/stat.h>
#include <sys/types.h>
#define fseek64 fseeko
#define ftell64 ftello
#define mkdir_one(p) mkdir((p), 0755)
#endif

#if defined(__ANDROID__)
#include <unistd.h>
/* Android: a .bin chosen in the system's file picker is a file descriptor the app holds
 * open, written into the app's copy of the cue sheet as /proc/self/fd/N
 * (ThotdActivity.java). Opening that path again can be refused (the picked file's own
 * folder need not be readable by the app), so the descriptor is duplicated instead. The
 * copies share one file position: every read here seeks first, and they are not concurrent. */
static FILE *open_rb(const char *path)
{
    int fd;
    char tail;
    if (sscanf(path, "/proc/self/fd/%d%c", &fd, &tail) == 1) {
        int dup_fd = dup(fd);
        FILE *f = dup_fd >= 0 ? fdopen(dup_fd, "rb") : NULL;
        if (!f && dup_fd >= 0) close(dup_fd);
        return f;
    }
    return fopen(path, "rb");
}
#else
#define open_rb(path) fopen((path), "rb")
#endif

#define USER_BYTES 2048u
#define PVD_FRAME 16u /* ISO 9660's primary volume descriptor */
#define MAX_DEPTH 8

/* ---- errors and logging ---------------------------------------------------- */

static void set_err(char *err, size_t errn, const char *fmt, ...)
{
    va_list ap;
    if (!err || !errn) return;
    va_start(ap, fmt);
    vsnprintf(err, errn, fmt, ap);
    va_end(ap);
}

static void say(disc_log_fn log, void *ctx, const char *fmt, ...)
{
    char line[1200];
    va_list ap;
    if (!log) return;
    va_start(ap, fmt);
    vsnprintf(line, sizeof line, fmt, ap);
    va_end(ap);
    log(ctx, line);
}

/* ---- little-endian helpers --------------------------------------------------- */

static uint32_t le32(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
static void put_le32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24); }
static void put_le16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }

/* ---- files --------------------------------------------------------------------- */

static int file_size(const char *path, long long *size)
{
    FILE *f = open_rb(path);
    if (!f) return 0;
    int ok = fseek64(f, 0, SEEK_END) == 0;
    long long n = ok ? (long long)ftell64(f) : -1;
    fclose(f);
    if (n < 0) return 0;
    *size = n;
    return 1;
}

int disc_mkdirs(const char *path)
{
    char buf[1500];
    size_t n = strlen(path);
    if (n >= sizeof buf) return -1;
    memcpy(buf, path, n + 1);
    for (size_t i = 1; i < n; i++) {
        if (buf[i] != '/' && buf[i] != '\\') continue;
        char keep = buf[i];
        buf[i] = 0;
        if (buf[i - 1] != ':') mkdir_one(buf);   /* "C:" is a drive, not a folder; EEXIST is fine */
        buf[i] = keep;
    }
    return 0;
}

/* ---- the .cue ------------------------------------------------------------------ */

static int msf_frames(const char *s, uint32_t *out)
{
    unsigned mm, ss, ff;
    if (sscanf(s, "%u:%u:%u", &mm, &ss, &ff) != 3 || ss >= 60 || ff >= 75) return -1;
    *out = (mm * 60 + ss) * 75 + ff;
    return 0;
}

/* The next whitespace-separated word from *p; quoted words lose their quotes. */
static int next_word(char **p, char *out, size_t n)
{
    char *s = *p;
    size_t k = 0;
    while (*s && isspace((unsigned char)*s)) s++;
    if (!*s) { *p = s; return 0; }
    if (*s == '"') {
        s++;
        while (*s && *s != '"' && k + 1 < n) out[k++] = *s++;
        if (*s == '"') s++;
    } else {
        while (*s && !isspace((unsigned char)*s) && k + 1 < n) out[k++] = *s++;
    }
    out[k] = 0;
    *p = s;
    return 1;
}

/* The .bin's path: the cue's folder plus the FILE line's name. */
static void bin_path_of(const char *cue, const char *name, char *out, size_t n)
{
    const char *slash = strrchr(cue, '/');
    const char *bslash = strrchr(cue, '\\');
    if (bslash && (!slash || bslash > slash)) slash = bslash;
    if (name[0] == '/' || name[0] == '\\' || (name[0] && name[1] == ':')) {   /* already a full path */
        snprintf(out, n, "%s", name);
        return;
    }
    if (slash) snprintf(out, n, "%.*s/%s", (int)(slash - cue), cue, name);
    else snprintf(out, n, "%s", name);
}

int disc_open(const char *cue, disc_t *d, char *err, size_t errn)
{
    FILE *f;
    char line[1024], bin_name[900] = "";
    int have_file = 0, cur = -1;
    memset(d, 0, sizeof *d);

    f = fopen(cue, "rb");
    if (!f) { set_err(err, errn, "cannot open the cue sheet %s", cue); return -1; }
    while (fgets(line, sizeof line, f)) {
        char *p = line, w[64], w2[64];
        if (!next_word(&p, w, sizeof w)) continue;
        if (!strcmp(w, "FILE")) {
            if (have_file) { fclose(f); set_err(err, errn, "%s: more than one FILE (one .bin per cue is supported)", cue); return -1; }
            if (!next_word(&p, bin_name, sizeof bin_name)) { fclose(f); set_err(err, errn, "%s: FILE without a name", cue); return -1; }
            have_file = 1;
        } else if (!strcmp(w, "TRACK")) {
            int n;
            if (!next_word(&p, w, sizeof w) || (n = atoi(w)) < 1 || n > DISC_MAX_TRACKS || d->ntracks >= DISC_MAX_TRACKS) {
                fclose(f); set_err(err, errn, "%s: a TRACK line with a bad number", cue); return -1;
            }
            if (!next_word(&p, w2, sizeof w2)) { fclose(f); set_err(err, errn, "%s: TRACK %d without a type", cue, n); return -1; }
            cur = d->ntracks++;
            d->track[cur].number = n;
            d->track[cur].audio = !strcmp(w2, "AUDIO");
            if (!d->track[cur].audio && strcmp(w2, "MODE1/2352")) {
                fclose(f);
                set_err(err, errn, "%s: track %d is %s; only MODE1/2352 data and AUDIO tracks are supported", cue, n, w2);
                return -1;
            }
        } else if (!strcmp(w, "INDEX")) {
            int idx;
            if (cur < 0 || !next_word(&p, w, sizeof w) || (idx = atoi(w)) != 1 || !next_word(&p, w2, sizeof w2)) continue;
            if (msf_frames(w2, &d->track[cur].start)) { fclose(f); set_err(err, errn, "%s: bad INDEX time %s", cue, w2); return -1; }
        }
    }
    fclose(f);

    if (!have_file || d->ntracks == 0) { set_err(err, errn, "%s: no FILE and TRACK lines", cue); return -1; }
    bin_path_of(cue, bin_name, d->bin, sizeof d->bin);
    if (!file_size(d->bin, (long long *)&d->bin_bytes)) {
        set_err(err, errn, "cannot read the .bin %s (named in the cue sheet)", d->bin);
        return -1;
    }
    if (d->bin_bytes % DISC_FRAME) {
        set_err(err, errn, "%s is %u bytes: not a whole number of 2352-byte frames (a cooked image is not supported)",
                d->bin, d->bin_bytes);
        return -1;
    }
    d->frames = d->bin_bytes / DISC_FRAME;
    d->data_sector = (int)DISC_FRAME;
    d->data_offset = 16;

    if (d->track[0].number != 1 || d->track[0].audio || d->track[0].start != 0) {
        set_err(err, errn, "%s: track 1 must be the data track starting at 00:00:00", cue);
        return -1;
    }
    for (int i = 0; i < d->ntracks; i++) {
        disc_track_t *t = &d->track[i];
        t->end = i + 1 < d->ntracks ? d->track[i + 1].start : d->frames;
        if (t->end <= t->start || t->end > d->frames) {
            set_err(err, errn, "%s: track %d's frames %u..%u are not inside the %u-frame .bin",
                    cue, t->number, t->start, t->end, d->frames);
            return -1;
        }
    }
    return 0;
}

/* ---- reading the .bin ------------------------------------------------------------ */

typedef struct {
    FILE *f;
    const disc_t *d;
} reader_t;

static int reader_open(reader_t *r, const disc_t *d, char *err, size_t errn)
{
    r->d = d;
    r->f = open_rb(d->bin);
    if (!r->f) { set_err(err, errn, "cannot open %s", d->bin); return -1; }
    return 0;
}

/* The 2048 user bytes of the data track's frame `lba`. */
static int read_user(reader_t *r, uint32_t lba, uint8_t out[USER_BYTES], char *err, size_t errn)
{
    if (lba >= r->d->frames) { set_err(err, errn, "the data runs past the end of the .bin (frame %u)", lba); return -1; }
    if (fseek64(r->f, (long long)lba * DISC_FRAME + r->d->data_offset, SEEK_SET) != 0 ||
        fread(out, 1, USER_BYTES, r->f) != USER_BYTES) {
        set_err(err, errn, "the .bin ends early (frame %u)", lba);
        return -1;
    }
    return 0;
}

/* ---- ISO 9660 -------------------------------------------------------------------- */

typedef struct {
    reader_t *r;
    disc_log_fn log;
    void *ctx;
    int force;
    const char *dest;
    int written, kept;
    char *err;
    size_t errn;
} extract_t;

/* A name from a directory record as the file is called here: ISO's ";1" dropped,
 * lowercase (the game's own folder is lowercase), and refused if it would leave
 * the folder. 0 when usable. */
static int clean_name(const uint8_t *raw, size_t len, char *out, size_t n)
{
    size_t k = 0;
    for (size_t i = 0; i < len && raw[i] != ';' && k + 1 < n; i++) {
        unsigned char c = raw[i];
        if (c == '/' || c == '\\' || c < 0x20) return -1;
        out[k++] = (char)tolower(c);
    }
    out[k] = 0;
    if (!k || !strcmp(out, ".") || !strcmp(out, "..") || out[0] == ':') return -1;
    return 0;
}

static int extract_file(extract_t *x, const char *rel, uint32_t lba, uint32_t len)
{
    char path[1400];
    long long have;
    snprintf(path, sizeof path, "%s/%s", x->dest, rel);
    if (!x->force && file_size(path, &have)) {     /* kept: the player's own copy stays */
        x->kept++;
        say(x->log, x->ctx, "kept   %s (exists)", rel);
        return 0;
    }
    disc_mkdirs(path);
    FILE *out = fopen(path, "wb");
    if (!out) { set_err(x->err, x->errn, "cannot write %s", path); return -1; }
    uint8_t buf[USER_BYTES];
    uint32_t left = len;
    for (uint32_t i = 0; left; i++) {
        if (read_user(x->r, lba + i, buf, x->err, x->errn)) { fclose(out); return -1; }
        uint32_t n = left < USER_BYTES ? left : USER_BYTES;
        if (fwrite(buf, 1, n, out) != n) { fclose(out); set_err(x->err, x->errn, "cannot write %s (disk full?)", path); return -1; }
        left -= n;
    }
    if (fclose(out)) { set_err(x->err, x->errn, "cannot write %s", path); return -1; }
    x->written++;
    say(x->log, x->ctx, "wrote  %s (%u bytes)", rel, len);
    return 0;
}

static int walk_dir(extract_t *x, uint32_t lba, uint32_t len, const char *prefix, int depth)
{
    uint8_t blk[USER_BYTES];
    if (depth > MAX_DEPTH) { set_err(x->err, x->errn, "the disc's folders nest too deep"); return -1; }
    for (uint32_t done = 0; done < len; done += USER_BYTES) {
        if (read_user(x->r, lba + done / USER_BYTES, blk, x->err, x->errn)) return -1;
        size_t pos = 0;
        while (pos < USER_BYTES) {
            uint8_t rl = blk[pos];
            if (rl == 0) break;                    /* records do not cross a sector: the rest is padding */
            if (pos + rl > USER_BYTES || rl < 34) { set_err(x->err, x->errn, "a bad directory record on the disc"); return -1; }
            const uint8_t *rec = blk + pos;
            uint8_t nlen = rec[32];
            /* "." (0) and ".." (1) are the folder itself and its parent: skipped */
            if (!(nlen == 1 && (rec[33] == 0 || rec[33] == 1)) && 33u + nlen <= rl) {
                char name[256], rel[1400];
                if (clean_name(rec + 33, nlen, name, sizeof name)) {
                    set_err(x->err, x->errn, "a file name on the disc would leave its folder");
                    return -1;
                }
                snprintf(rel, sizeof rel, "%s%s", prefix, name);
                if (rec[25] & 2) {                 /* a folder: its own records, with the same rules */
                    char sub[1400];
                    snprintf(sub, sizeof sub, "%s/", rel);
                    if (walk_dir(x, le32(rec + 2), le32(rec + 10), sub, depth + 1)) return -1;
                } else if (extract_file(x, rel, le32(rec + 2), le32(rec + 10))) {
                    return -1;
                }
            }
            pos += rl;
        }
    }
    return 0;
}

int disc_extract_data(const disc_t *d, const char *dest, int force,
                      disc_log_fn log, void *ctx, char *err, size_t errn)
{
    reader_t r;
    uint8_t pvd[USER_BYTES];
    if (reader_open(&r, d, err, errn)) return -1;
    if (read_user(&r, PVD_FRAME, pvd, err, errn) || memcmp(pvd + 1, "CD001", 5) != 0) {
        fclose(r.f);
        set_err(err, errn, "track 1 of %s has no ISO 9660 file system: not a PC game CD", d->bin);
        return -1;
    }
    /* the root folder's record: 34 bytes at 156 of the volume descriptor */
    const uint8_t *root = pvd + 156;
    extract_t x = { &r, log, ctx, force, dest, 0, 0, err, errn };
    if (root[32] != 1) { fclose(r.f); set_err(err, errn, "the disc's root record is unusual"); return -1; }
    int rc = walk_dir(&x, le32(root + 2), le32(root + 10), "", 0);
    fclose(r.f);
    if (rc) return -1;
    say(log, ctx, "data: %d file(s) written, %d kept", x.written, x.kept);
    return x.written;
}

/* ---- the audio ----------------------------------------------------------------------- */

#define AUDIO_CHUNK_FRAMES 512u

static void wav_header(uint8_t h[44], uint32_t data_bytes)
{
    memcpy(h, "RIFF", 4);
    put_le32(h + 4, 36 + data_bytes);
    memcpy(h + 8, "WAVEfmt ", 8);
    put_le32(h + 16, 16);
    put_le16(h + 20, 1);           /* PCM */
    put_le16(h + 22, 2);           /* stereo */
    put_le32(h + 24, 44100);
    put_le32(h + 28, 44100 * 4);   /* bytes a second */
    put_le16(h + 32, 4);           /* bytes a frame */
    put_le16(h + 34, 16);          /* bits a sample */
    memcpy(h + 36, "data", 4);
    put_le32(h + 40, data_bytes);
}

int disc_extract_audio(const disc_t *d, const char *dest, int force,
                       disc_log_fn log, void *ctx, char *err, size_t errn)
{
    reader_t r;
    int written = 0;
    uint8_t *chunk = NULL;
    if (reader_open(&r, d, err, errn)) return -1;
    chunk = malloc((size_t)AUDIO_CHUNK_FRAMES * DISC_FRAME);
    if (!chunk) { fclose(r.f); set_err(err, errn, "out of memory"); return -1; }

    for (int i = 0; i < d->ntracks; i++) {
        const disc_track_t *t = &d->track[i];
        if (!t->audio) continue;
        char path[1400];
        uint32_t frames = t->end - t->start, bytes = frames * DISC_FRAME;
        snprintf(path, sizeof path, "%s/Track%02d.wav", dest, t->number);
        long long have;
        if (!force && file_size(path, &have) && have == 44 + (long long)bytes) {
            say(log, ctx, "kept   Track%02d.wav (exists)", t->number);
            continue;
        }
        disc_mkdirs(path);
        FILE *out = fopen(path, "wb");
        uint8_t h[44];
        if (!out) { free(chunk); fclose(r.f); set_err(err, errn, "cannot write %s", path); return -1; }
        wav_header(h, bytes);
        int ok = fwrite(h, 1, 44, out) == 44;
        if (ok && fseek64(r.f, (long long)t->start * DISC_FRAME, SEEK_SET) != 0) ok = 0;
        for (uint32_t done = 0; ok && done < frames; ) {
            uint32_t n = frames - done < AUDIO_CHUNK_FRAMES ? frames - done : AUDIO_CHUNK_FRAMES;
            if (fread(chunk, DISC_FRAME, n, r.f) != n) ok = 0;
            else if (fwrite(chunk, DISC_FRAME, n, out) != n) ok = 0;
            done += n;
        }
        if (fclose(out) != 0) ok = 0;
        if (!ok) {
            free(chunk); fclose(r.f);
            set_err(err, errn, "cannot write %s (the .bin ends early or the disk is full)", path);
            return -1;
        }
        written++;
        say(log, ctx, "wrote  Track%02d.wav (%u seconds)", t->number, frames / 75);
    }
    free(chunk);
    fclose(r.f);
    return written;
}
