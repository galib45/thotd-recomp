/*
 * watcom_sections.c - the one fix pcrecomp's PE loader needs for these images.
 *
 * pe_loader.c copies each section's raw data as min(SizeOfRawData, VirtualSize).
 * The Watcom linker that built thotd.exe and gamebios.dll leaves VirtualSize 0
 * on every section, so that copy is 0 bytes and the code and data are never
 * loaded (the game then dies on zero-filled pages). The raw size is the only
 * size there is for these sections, so this copies it, after the mapper has
 * run. Call it on every image right after recomp_pe_map.
 *
 * Valid only when the image was mapped at its own ImageBase: the mapper
 * relocates over whatever it copied, so after a relocation this copy would
 * land on the wrong bytes. thotd.exe and the rebased gamebios.dll both map at
 * their ImageBase, and this refuses any other base.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "pe_format.h"
#include "pe_loader.h"
#include "win32hle.h"

int thotd_fix_watcom_sections(const char *path, const pe_image *img) {
    if (img->base != img->image_base) {
        fprintf(stderr, "[watcom] %s mapped at 0x%08X, not its ImageBase: refusing\n",
                path, img->base);
        return 1;
    }

    FILE *f = fopen(path, "rb");
    if (!f) { fprintf(stderr, "[watcom] cannot reopen %s\n", path); return 1; }
    fseek(f, 0, SEEK_END);
    long flen = ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t *file = malloc(flen > 0 ? (size_t)flen : 1);
    if (!file || fread(file, 1, (size_t)flen, f) != (size_t)flen) {
        fclose(f); free(file);
        fprintf(stderr, "[watcom] cannot read %s\n", path);
        return 1;
    }
    fclose(f);

    /* NT headers at e_lfanew, then the section table after the optional header. */
    pe_dos_header *dos = (pe_dos_header *)file;
    pe_nt_headers32 *nt = (pe_nt_headers32 *)(file + dos->e_lfanew);
    pe_section_header *sec = (pe_section_header *)((uint8_t *)&nt->OptionalHeader
                                                   + nt->FileHeader.SizeOfOptionalHeader);
    int copied = 0;
    for (int i = 0; i < nt->FileHeader.NumberOfSections; i++) {
        uint32_t rsize = sec[i].SizeOfRawData, roff = sec[i].PointerToRawData;
        uint32_t va = sec[i].VirtualAddress;
        if (sec[i].VirtualSize != 0 || !rsize || !roff) continue;   /* the mapper got it, or .bss */
        if ((uint64_t)roff + rsize > (uint64_t)flen || (uint64_t)va + rsize > img->span) {
            fprintf(stderr, "[watcom] section %d of %s runs past the file or image\n", i, path);
            free(file);
            return 1;
        }
        memcpy(hle_ptr(img->base + va), file + roff, rsize);
        copied++;
    }
    free(file);
    fprintf(stderr, "[watcom] %s: %d section(s) loaded from raw data\n", path, copied);
    return 0;
}
