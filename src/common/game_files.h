/*
 * game_files.h - what both hosts (src/linux, src/windows) share about the
 * game's files: where the exe is, the folder paths, the C:\ install path the
 * game uses, and the PE entry point. Platform-neutral C only.
 */
#ifndef THOTD_GAME_FILES_H
#define THOTD_GAME_FILES_H

#include <stddef.h>
#include <stdint.h>

/* The patched exe the lifter reads and the hosts run (README: game/). */
#define THOTD_GAME_DIR "game"
#define THOTD_GAME_EXE "thotd_nocd.exe"

/* The folder part of path, without a trailing separator ("/" or "\"); "." when
 * the path has none. out always gets a terminated string (truncated if needed). */
void thotd_dirname(const char *path, char *out, size_t n);

/* The game's exe, into out:
 *   arg (argv[1]) if given,
 *   else game/thotd_nocd.exe beside self_dir (the host's own folder),
 *   else game/thotd_nocd.exe in the working directory.
 * Returns 0 when a file was found, 1 when none exists. */
int thotd_find_exe(const char *arg, const char *self_dir, char *out, size_t n);

/* A path the game uses, as a host path. A leading "C:\" or "C:/" is the install
 * folder the game was made for: it becomes game_dir + the rest. Anything else
 * is returned unchanged (p itself). buf receives the rewritten path. */
const char *thotd_guest_path(const char *game_dir, const char *p, char *buf, size_t n);

/* The entry point of a 32-bit PE file, as an RVA (AddressOfEntryPoint). Reads
 * the header bytes directly, so it needs no Windows headers. 0 on success. */
int thotd_pe_entry_rva(const char *path, uint32_t *rva);

#endif
