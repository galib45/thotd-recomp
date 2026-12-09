/* Windowed DirectDraw for the game's exclusive 640x480x8 (ddraw_window.c). */
#pragma once

/* Hook DirectDraw (IDirectDraw and IDirectDraw2, ddraw.dll's own vtables)
 * before the game makes its object. 0: not hooked, run full screen. */
int ddw_install(void);
/* Hook (again) the object the game's DirectDrawCreate returned. */
void ddw_hook_object(void *dd);
