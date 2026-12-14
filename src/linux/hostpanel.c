/*
 * hostpanel.c (linux) - the F9 host settings panel. It is drawn inside the game window (overlay.c), in the
 * place of the F10 box, so it is not a second window.
 *
 * Input. The game's event pump (pcrecomp, screen.c) reads the window's keys and mouse. While the panel is
 * open, an SDL event filter (SDL_SetEventFilter) takes those events off the queue and keeps them here, so
 * the game gets no keys and no clicks. F9 is let through, so the key hook closes the panel as it opened it.
 * hp_frame runs on the video thread, once per present, and handles the kept events.
 *
 * Keys: Up and Down move through the rows and the Close button; Left changes a row back, Right, Enter and
 * Space change it forward (on Close, Enter closes); Escape or F9 closes the panel.
 * Mouse: click "<" or ">" to change a row, a row's label to select it, or Close to close the panel.
 *
 * The pointer is shown while the panel is open (pcrecomp hides it for the game's own cursor), and the
 * mouse is released so it can reach the panel. On close, the pointer goes back as it was.
 */
#include <SDL2/SDL.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>

#include "hostmenu.h"
#include "hostpanel.h"
#include "hotkeys.h"
#include "win32hle.h"

#define QMAX 128

static int g_open;
static int g_sel;
static pthread_mutex_t g_mx = PTHREAD_MUTEX_INITIALIZER;
static SDL_Event g_q[QMAX];
static int g_nq;

/* The pointer as the game left it, put back on close. */
static int g_cursor_shown;
static SDL_Cursor *g_cursor_was;

static void enqueue(const SDL_Event *e) {
    pthread_mutex_lock(&g_mx);
    if (g_nq < QMAX) g_q[g_nq++] = *e;
    pthread_mutex_unlock(&g_mx);
}

/* The event filter: SDL runs it as each event is queued. While the panel is open the game's keys and
 * mouse are kept here (returns 0, so they are not queued for the game); F9 passes, to close the panel. */
static int filter(void *userdata, SDL_Event *e) {
    (void)userdata;
    if (!g_open) return 1;
    switch (e->type) {
    case SDL_KEYDOWN:
        if (e->key.keysym.scancode == SDL_SCANCODE_F9) return 1;   /* closes the panel, through the key hook */
        enqueue(e);
        return 0;
    case SDL_KEYUP:
    case SDL_MOUSEBUTTONDOWN:
    case SDL_MOUSEBUTTONUP:
    case SDL_MOUSEWHEEL:
        enqueue(e);
        return 0;
    case SDL_MOUSEMOTION:
    case SDL_TEXTINPUT:
    case SDL_TEXTEDITING:
        return 0;                       /* the panel does not use them: dropped, not kept */
    default:
        return 1;                       /* window events and quit pass as before */
    }
}

void hp_install(void) {
    SDL_SetEventFilter(filter, NULL);
}

int hp_is_open(void) { return g_open; }

int hp_selected(void) { return g_sel; }

void hp_toggle(void) {
    pthread_mutex_lock(&g_mx);
    g_nq = 0;                            /* input kept for the old state is not replayed */
    pthread_mutex_unlock(&g_mx);
    g_open = !g_open;
    hle_screen_confine(g_open ? 0 : (hk_grab_on() ? 1 : 0));   /* the pointer reaches the panel while it is open */
    if (g_open) {
        g_cursor_shown = SDL_ShowCursor(SDL_QUERY);
        g_cursor_was = SDL_GetCursor();
        SDL_SetCursor(SDL_GetDefaultCursor());
        SDL_ShowCursor(SDL_ENABLE);
    } else {
        SDL_SetCursor(g_cursor_was);
        SDL_ShowCursor(g_cursor_shown);
    }
    fprintf(stderr, "[panel] %s (F9), pointer %s\n", g_open ? "open" : "closed", SDL_ShowCursor(SDL_QUERY) ? "shown" : "hidden");
}

/* A click or a tap at a window pixel: "<" or ">" changes a row, a row's label selects it, Close closes. */
void hp_click(int x, int y) {
    int close = hm_row_count();
    int row = 0, part = 0;
    if (!g_open || !hp_hit(x, y, &row, &part)) return;
    g_sel = row;
    if (row == close) { hp_toggle(); return; }
    if (part == HP_HIT_LEFT) hm_step(row, -1);
    else if (part == HP_HIT_RIGHT) hm_step(row, +1);
}

/* The rows are the settings, then the Close button. */
static void handle(const SDL_Event *e) {
    int close = hm_row_count();          /* the index of the Close button */
    int items = close + 1;
    switch (e->type) {
    case SDL_KEYDOWN:
        switch (e->key.keysym.scancode) {
        case SDL_SCANCODE_ESCAPE:   hp_toggle(); break;
        case SDL_SCANCODE_UP:       g_sel = (g_sel + items - 1) % items; break;
        case SDL_SCANCODE_DOWN:     g_sel = (g_sel + 1) % items; break;
        case SDL_SCANCODE_LEFT:     hm_step(g_sel, -1); break;
        case SDL_SCANCODE_RIGHT:    hm_step(g_sel, +1); break;
        case SDL_SCANCODE_RETURN:
        case SDL_SCANCODE_KP_ENTER:
        case SDL_SCANCODE_SPACE:
            if (g_sel == close) hp_toggle();
            else hm_step(g_sel, +1);
            break;
        default:                    break;
        }
        break;
    case SDL_MOUSEBUTTONDOWN:
        if (e->button.button == SDL_BUTTON_LEFT) hp_click(e->button.x, e->button.y);
        break;
    default:
        break;
    }
}

/* Once per presented game frame, on the video thread: handles the input the filter kept. */
void hp_frame(void) {
    if (!g_open) return;
    SDL_Event local[QMAX];
    int n;
    pthread_mutex_lock(&g_mx);
    n = g_nq;
    memcpy(local, g_q, sizeof(SDL_Event) * (size_t)n);
    g_nq = 0;
    pthread_mutex_unlock(&g_mx);
    for (int i = 0; i < n && g_open; i++) handle(&local[i]);
}
