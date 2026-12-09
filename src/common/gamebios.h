/*
 * gamebios.h - the four gamebios.dll imports The House of the Dead's exe calls,
 * as plain C. gamebios.dll is the driver for a light-gun interface board. The
 * host has no board, so the mouse stands in for the gun:
 *
 *   gbInitDeviceDriver()             -> 0.
 *   gblGetCursorPosition(dev,&x,&y)  -> GB_OK, with the host cursor as the gun's position.
 *   gblGetButtonStatus(dev)          -> 1 while the button is held, else 0.
 *                                       Device 0 = left button, 1 = right.
 *                                       ASSUMPTION: the DLL's 2-bit field reads 1 for
 *                                       pressed; confirm in play.
 *   gblSetScreenMode(mode)           -> GB_OK, the DLL's success result.
 *
 * This header is the logic. Each host wraps it in its own calling-convention
 * glue (src/linux/gamebios.c for win32hle, src/windows/gamebios.c for native32)
 * and provides the two input functions below.
 */
#ifndef THOTD_GAMEBIOS_H
#define THOTD_GAMEBIOS_H

#include <stdint.h>

#define GB_OK 0x4Fu   /* the DLL's success result */

/* Provided by the host (its input layer). */
int thotd_host_cursor(int *x, int *y);     /* screen coordinates; 0 on failure */
int thotd_host_key_down(int vk);           /* nonzero while the virtual key is held */

/* The DLL's answers, from the host's input. */
uint32_t thotd_gb_get_cursor_position(uint32_t dev, int *x, int *y);
uint32_t thotd_gb_get_button_status(uint32_t dev);

#endif
