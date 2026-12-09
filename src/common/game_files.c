/*
 * game_files.c - the platform-neutral half of the game's file handling
 * (game_files.h). Paths use "/" or "\" on either host; the separator written
 * back is the host's own.
 */
#include "game_files.h"

#include <stdio.h>
#include <string.h>

#ifdef _WIN32
#define THOTD_SEP '\\'
#else
#define THOTD_SEP '/'
#endif

static int is_sep(char c) { return c == '/' || c == '\\'; }

static void copy_str(char *out, size_t n, const char *s) {
    if (n == 0) return;
    snprintf(out, n, "%s", s);
}

static int file_exists(const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    fclose(f);
    return 1;
}

void thotd_dirname(const char *path, char *out, size_t n) {
    const char *last = NULL;
    for (const char *p = path; *p; p++)
        if (is_sep(*p)) last = p;
    if (!last) {
        copy_str(out, n, ".");
        return;
    }
    size_t len = (size_t)(last - path);
    if (len == 0) len = 1;            /* "/x" -> "/" */
    if (len >= n) len = n - 1;
    memcpy(out, path, len);
    out[len] = 0;
}

int thotd_find_exe(const char *arg, const char *self_dir, char *out, size_t n) {
    if (arg && *arg) {
        copy_str(out, n, arg);
        return file_exists(out) ? 0 : 1;
    }
    if (self_dir && *self_dir) {
        snprintf(out, n, "%s%c%s%c%s", self_dir, THOTD_SEP, THOTD_GAME_DIR, THOTD_SEP, THOTD_GAME_EXE);
        if (file_exists(out)) return 0;
    }
    snprintf(out, n, "%s%c%s", THOTD_GAME_DIR, THOTD_SEP, THOTD_GAME_EXE);
    return file_exists(out) ? 0 : 1;
}

const char *thotd_guest_path(const char *game_dir, const char *p, char *buf, size_t n) {
    if (p && (p[0] == 'C' || p[0] == 'c') && p[1] == ':' && is_sep(p[2])) {
        snprintf(buf, n, "%s%c%s", game_dir, THOTD_SEP, p + 3);
        return buf;
    }
    return p;
}

int thotd_pe_entry_rva(const char *path, uint32_t *rva) {
    FILE *f = fopen(path, "rb");
    if (!f) return 1;
    unsigned char h[0x40];
    int ok = fread(h, 1, sizeof h, f) == sizeof h && h[0] == 'M' && h[1] == 'Z';
    uint32_t nt = ok ? (uint32_t)h[0x3C] | (uint32_t)h[0x3D] << 8 | (uint32_t)h[0x3E] << 16 | (uint32_t)h[0x3F] << 24 : 0;
    /* NT signature "PE\0\0", the 20-byte file header, then the optional header:
     * AddressOfEntryPoint is its 16th byte. */
    unsigned char sig[4 + 20 + 20];
    ok = ok && nt > 0 && fseek(f, (long)nt, SEEK_SET) == 0 && fread(sig, 1, sizeof sig, f) == sizeof sig &&
         sig[0] == 'P' && sig[1] == 'E' && sig[2] == 0 && sig[3] == 0;
    fclose(f);
    if (!ok) return 1;
    const unsigned char *opt = sig + 4 + 20;
    *rva = (uint32_t)opt[16] | (uint32_t)opt[17] << 8 | (uint32_t)opt[18] << 16 | (uint32_t)opt[19] << 24;
    return 0;
}
