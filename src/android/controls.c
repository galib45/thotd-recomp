/*
 * controls.c - the on-screen controls (Compose: android/.../Ui.kt) as the game's mouse and keys.
 *
 * The game's cursor (the hand in menus, the crosshair in a stage) is its own: the sum of the mouse
 * movement it reads from DirectInput, held inside the screen; it never asks where the pointer is
 * (seen on the desktop under Xvfb, docs/research/android-port-plan.md). Its place is in the game's
 * memory, though: the dwords at 0x12FDB90 and 0x12FDB94, x and y in game pixels (found by moving it
 * in known steps and comparing snapshots; they follow the hand in menus too). So a finger's place on
 * the picture is reached by sending the difference between it and where the cursor is, then waiting
 * until the game has read it (the cursor changed) before sending the next correction: this follows the
 * game's own rate of reads, which the presented frames do not tell. (The first version pushed the
 * cursor into the corner and moved it out again a presented frame later; on a 60 Hz phone both reached
 * the game in one read during a stage, and the crosshair stayed put.) Should the cursor not answer
 * (a screen that keeps it elsewhere), the corner method is the fallback. Touching never fires.
 *
 * Two ways to aim (the Aiming setting, Ui.kt): Drag, the default: a finger going down stores where the
 * cursor is and moves nothing; sliding moves the cursor from there by as much as the finger moved (the
 * picture's width of finger is the screen's width of cursor). Touch point: the cursor goes to the
 * finger's place on the picture and follows it. (The maintainer, playing on the phone: the jump on
 * touch-down was hard to aim with; the slide's movement was right.)
 *
 *   Shoot (Click in menus)  the left button, held while the finger is on it; a press that comes
 *                           while the cursor is on its way is held back until it is there
 *   Reload                  the right button (the game's other button reloads)
 *   Pause, Start            Escape and Enter, tapped
 *
 * A button is held down at least BUTTON_HOLD_MS: the game reads the state once a frame, and a quick
 * tap's down and up came in one pump pass and were never seen down.
 *
 * Menu or stage (controls_mode, for the screens to swap Shoot for Click and hide Reload and Pause):
 * two of the game's variables, found by comparing its memory in menus, in stages and paused (desktop,
 * Xvfb; two routes: PC Mode and Arcade, pause and Exit, Options): the dword at 0x5CED94 is 1 in a stage
 * (paused too) and 0 in the menus, the title and the attract demo; the one at 0xC64CA0 is 1 only while
 * paused. Both are this disc build's, the one the code is lifted from.
 *
 * SDL's own touches (fingers on the game's surface, and the mouse events it makes from them) are
 * dropped: the controls are the only touch input.
 */
#include "controls.h"

#include <SDL2/SDL.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>

#include "hostmenu.h"
#include "win32hle.h"

#define WM_LBUTTONDOWN 0x0201u
#define WM_LBUTTONUP   0x0202u
#define WM_RBUTTONDOWN 0x0204u
#define WM_RBUTTONUP   0x0205u
#define VK_RETURN 0x0D
#define VK_ESCAPE 0x1B

#define BTN_SHOOT 0              /* Native.kt */
#define BTN_RELOAD 1
#define BTN_PAUSE 2
#define BTN_START 3

#define VA_IN_STAGE 0x5CED94u
#define VA_PAUSED   0xC64CA0u
#define VA_CURSOR_X 0x12FDB90u   /* the game's cursor, game pixels (see the top) */
#define VA_CURSOR_Y 0x12FDB94u
#define ANSWER_FRAMES 6          /* frames to wait for the cursor to take a correction */

#define BUTTON_HOLD_MS 60
#define KEY_HOLD_MS 80
#define QMAX 64

static SDL_EventFilter g_prev;
static void *g_prev_ud;
static void (*g_prev_poll)(void);
static void (*g_prev_frame)(const uint8_t *, int, int, int, int);
static volatile unsigned g_frames;                /* presented frames (the frame hook) */
static volatile int g_started;

/* from the UI thread */
static pthread_mutex_t g_mx = PTHREAD_MUTEX_INITIALIZER;
static struct { int id, down; } g_q[QMAX];
static struct { int phase; float x, y; } g_aq[QMAX];   /* the finger on the picture: AIM_* and 0..1 */
static int g_naq;
static int g_nq;
static int g_step_row = -1, g_step_dir;

/* on the game's thread */
enum { AIM_DOWN = 0, AIM_MOVE = 1, AIM_UP = 2, AIM_LOST = 3 };  /* Native.kt; LOST: ended without a lift */
#define LOG_MAX 300                               /* touch log lines (logcat) */
static int g_aiming;                              /* a target to reach (a finger down, or a tap not yet reached) */
static int g_finger;                              /* the finger is still down */
static int g_tx, g_ty;                            /* the target, in game pixels */
static int g_sent;                                /* a correction is on its way */
static int g_sent_x, g_sent_y;                    /* where the cursor was when it was sent */
static unsigned g_sent_frame;
static int g_misses;                              /* corrections the cursor did not take */
static int g_homing;                              /* fallback: pushed to 0,0, the target goes next */
static volatile int g_relative = 1;               /* Drag (1) or Touch point (0): controls_set_aim_relative */
static int g_base_x, g_base_y;                    /* Drag: the cursor when the finger went down */
static float g_f0x, g_f0y;                        /* Drag: where the finger went down, 0..1 of the picture */
static unsigned g_shoot_frame;                    /* when a held-back Shoot came */
static int g_shoot_waiting;                       /* Shoot pressed while the cursor was on its way */
static int g_logged;                              /* touch log lines so far (LOG_MAX) */
static int g_moves;                               /* this drag's moves, for its log line */
static int g_down[2];                             /* left, right: down for the game */
static int g_up_due[2];                           /* lifted early: up once held long enough */
static uint32_t g_down_at[2];
static int g_key_down;
static uint32_t g_key_vk, g_key_scan, g_key_at;

void controls_aim(int phase, float x, float y) {
    pthread_mutex_lock(&g_mx);
    if (g_naq < QMAX) g_aq[g_naq].phase = phase, g_aq[g_naq].x = x, g_aq[g_naq].y = y, g_naq++;
    else if (phase == AIM_MOVE) g_aq[g_naq - 1].x = x, g_aq[g_naq - 1].y = y;   /* full: the latest place */
    pthread_mutex_unlock(&g_mx);
}

void controls_button(int id, int down) {
    pthread_mutex_lock(&g_mx);
    if (g_nq < QMAX) g_q[g_nq].id = id, g_q[g_nq].down = down, g_nq++;
    pthread_mutex_unlock(&g_mx);
}

void controls_setting_step(int row, int dir) {
    pthread_mutex_lock(&g_mx);
    g_step_row = row, g_step_dir = dir;
    pthread_mutex_unlock(&g_mx);
}

int controls_mode(void) {
    if (!g_started) return -1;
    if (MEM32(VA_IN_STAGE) != 1) return 0;
    return MEM32(VA_PAUSED) == 1 ? 0 : 1;
}

static void mouse_button(int b, int down) {       /* b: 0 left, 1 right */
    int x, y;
    hle_input_position(&x, &y);
    hle_input_mouse(b ? (down ? WM_RBUTTONDOWN : WM_RBUTTONUP) : (down ? WM_LBUTTONDOWN : WM_LBUTTONUP), x, y);
}

static void press(int b) {
    if (g_down[b]) return;
    mouse_button(b, 1);
    g_down[b] = 1, g_up_due[b] = 0, g_down_at[b] = SDL_GetTicks();
}

static void lift(int b) {
    if (g_down[b]) g_up_due[b] = 1;
}

static void tap_key(uint32_t vk, uint32_t scan) {
    if (g_key_down) hle_input_key(0, g_key_vk, g_key_scan);
    hle_input_key(1, vk, scan);
    g_key_vk = vk, g_key_scan = scan, g_key_down = 1, g_key_at = SDL_GetTicks();
}

static void game_size(int *w, int *h) {
    int bpp = 8;
    *w = 640, *h = 480;
    hle_dd_mode(w, h, &bpp);
    if (*w <= 0 || *h <= 0) *w = 640, *h = 480;
}

static void cursor(int *x, int *y) { *x = (int)MEM32(VA_CURSOR_X), *y = (int)MEM32(VA_CURSOR_Y); }

static int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

static void aim(int phase, float fx, float fy) {
    int gw, gh;
    game_size(&gw, &gh);
    if (phase == AIM_UP || phase == AIM_LOST) {      /* the cursor still goes on to the last place */
        g_finger = 0;
        if (g_logged < LOG_MAX) {
            int x, y;
            cursor(&x, &y);
            g_logged++;
            fprintf(stderr, "[controls] %s: finger %.3f,%.3f -> %.3f,%.3f in %d moves; from %d,%d to target %d,%d; "
                    "cursor %d,%d (mode %d)\n", phase == AIM_LOST ? "LOST" : "lift", g_f0x, g_f0y, fx, fy, g_moves,
                    g_base_x, g_base_y, g_tx, g_ty, x, y, controls_mode());
        }
        return;
    }
    if (phase == AIM_MOVE) g_moves++;
    if (g_relative) {
        if (phase == AIM_DOWN) {                      /* store where the cursor is; move nothing yet */
            int x, y;
            cursor(&x, &y);
            if (x < 0 || y < 0 || x >= gw || y >= gh) x = g_tx, y = g_ty;   /* not readable: the last target */
            g_base_x = x, g_base_y = y, g_f0x = fx, g_f0y = fy;
            g_finger = 1, g_misses = 0, g_moves = 0;
            g_tx = x, g_ty = y;                       /* a tap without a slide keeps it here */
            return;
        }
        g_tx = clampi(g_base_x + (int)((fx - g_f0x) * gw + (fx > g_f0x ? 0.5f : -0.5f)), 0, gw - 1);
        g_ty = clampi(g_base_y + (int)((fy - g_f0y) * gh + (fy > g_f0y ? 0.5f : -0.5f)), 0, gh - 1);
        g_aiming = 1;
        return;
    }
    if (fx < 0) fx = 0;
    if (fx > 1) fx = 1;
    if (fy < 0) fy = 0;
    if (fy > 1) fy = 1;
    g_tx = (int)(fx * (gw - 1) + 0.5f), g_ty = (int)(fy * (gh - 1) + 0.5f);
    if (phase == AIM_DOWN) {
        g_aiming = 1, g_finger = 1, g_misses = 0, g_moves = 0;
        g_f0x = fx, g_f0y = fy;
        cursor(&g_base_x, &g_base_y);
    }
}

void controls_set_aim_relative(int on) {
    g_relative = on != 0;
    fprintf(stderr, "[controls] aiming: %s\n", on ? "drag" : "touch point");
}

/* Once a pass: the next correction to the target, when the game has taken the last one. */
static void aim_step(void) {
    if (!g_aiming) return;
    int x, y, gw, gh;
    cursor(&x, &y);
    game_size(&gw, &gh);
    if (g_homing) {                                       /* fallback: pushed to 0,0 a frame ago */
        if (g_frames == g_sent_frame) return;
        hle_input_motion(g_tx, g_ty);
        g_homing = 0, g_aiming = g_finger, g_sent = 0;
        return;
    }
    if (g_sent) {
        if (x == g_sent_x && y == g_sent_y && g_frames - g_sent_frame < ANSWER_FRAMES) return;   /* not read yet */
        if (x == g_sent_x && y == g_sent_y) {             /* it did not move: the cursor is not there */
            g_misses++;
            if (g_logged < LOG_MAX) g_logged++, fprintf(stderr, "[controls] the cursor did not take %+d,%+d at %d,%d\n",
                                                        g_tx - x, g_ty - y, x, y);
        }
        g_sent = 0;
    }
    int known = x >= 0 && y >= 0 && x < gw && y < gh;
    if (!known || g_misses >= 2) {                        /* the corner method */
        hle_input_motion(-2 * gw, -2 * gh);
        g_homing = 1, g_sent_frame = g_frames, g_misses = 0;
        if (g_logged < LOG_MAX) g_logged++, fprintf(stderr, "[controls] the cursor does not answer at %d,%d: from the corner\n", x, y);
        return;
    }
    if (x == g_tx && y == g_ty) {                         /* there */
        if (!g_finger) g_aiming = 0;
        return;
    }
    hle_input_motion(g_tx - x, g_ty - y);
    g_sent = 1, g_sent_x = x, g_sent_y = y, g_sent_frame = g_frames;
}

/* Shoot fires once the cursor is at the target (or after a few frames, should it not get there). */
static int aim_settled(void) {
    if (g_relative && !g_homing) return 1;                /* Drag: it fires where the crosshair is */
    if (!g_aiming || g_homing) return !g_homing;
    int x, y;
    cursor(&x, &y);
    return (x == g_tx && y == g_ty) || g_frames - g_shoot_frame > 8;
}

static void frame(const uint8_t *px, int w, int h, int pitch, int bpp) {
    g_frames++;
    if (g_prev_frame) g_prev_frame(px, w, h, pitch, bpp);
}

/* SDL's touches on the game's surface: dropped (see the top). */
static int filter(void *ud, SDL_Event *e) {
    (void)ud;
    switch (e->type) {
    case SDL_FINGERDOWN: case SDL_FINGERMOTION: case SDL_FINGERUP:
        return 0;
    case SDL_MOUSEMOTION:
        if (e->motion.which == SDL_TOUCH_MOUSEID) return 0;
        break;
    case SDL_MOUSEBUTTONDOWN: case SDL_MOUSEBUTTONUP:
        if (e->button.which == SDL_TOUCH_MOUSEID) return 0;
        break;
    default: break;
    }
    return g_prev ? g_prev(g_prev_ud, e) : 1;
}

/* pcrecomp's pump, on the game's thread. */
static void poll(void) {
    uint32_t now = SDL_GetTicks();
    int n, na, step_row, step_dir;
    struct { int id, down; } q[QMAX];
    struct { int phase; float x, y; } aq[QMAX];
    pthread_mutex_lock(&g_mx);
    n = g_nq, na = g_naq;
    memcpy(q, g_q, sizeof(q[0]) * (size_t)n);
    memcpy(aq, g_aq, sizeof(aq[0]) * (size_t)na);
    g_nq = g_naq = 0;
    step_row = g_step_row, step_dir = g_step_dir;
    g_step_row = -1;
    pthread_mutex_unlock(&g_mx);

    if (step_row >= 0) hm_step(step_row, step_dir);
    for (int i = 0; i < na; i++) aim(aq[i].phase, aq[i].x, aq[i].y);
    aim_step();

    for (int i = 0; i < n; i++) {
        switch (q[i].id) {
        case BTN_SHOOT:
            if (q[i].down) {
                g_shoot_frame = g_frames;                  /* aim_settled's timeout counts from here */
                if (aim_settled()) press(0);
                else g_shoot_waiting = 1;
            } else {
                if (g_shoot_waiting) g_shoot_waiting = 2; else lift(0);    /* 2: lifted before its press */
            }
            break;
        case BTN_RELOAD: if (q[i].down) press(1); else lift(1); break;
        case BTN_PAUSE:  if (q[i].down) tap_key(VK_ESCAPE, 0x01); break;
        case BTN_START:  if (q[i].down) tap_key(VK_RETURN, 0x1C); break;
        default: break;
        }
    }
    if (g_shoot_waiting && aim_settled()) {         /* the cursor is there: the held-back press */
        press(0);
        if (g_shoot_waiting == 2) lift(0);
        g_shoot_waiting = 0;
    }
    for (int b = 0; b < 2; b++)
        if (g_up_due[b] && now - g_down_at[b] >= BUTTON_HOLD_MS) {
            mouse_button(b, 0);
            g_down[b] = 0, g_up_due[b] = 0;
        }
    if (g_key_down && now - g_key_at >= KEY_HOLD_MS) {
        hle_input_key(0, g_key_vk, g_key_scan);
        g_key_down = 0;
    }
    g_started = 1;
    if (g_prev_poll) g_prev_poll();
}

void controls_install(void) {
    SDL_GetEventFilter(&g_prev, &g_prev_ud);     /* the panel's (hp_install) */
    SDL_SetEventFilter(filter, NULL);
    g_prev_poll = hle_screen_poll_hook;
    hle_screen_poll_hook = poll;
    g_prev_frame = hle_screen_frame_hook;
    hle_screen_frame_hook = frame;
    fprintf(stderr, "[controls] touch aims, buttons fire (Compose); menu or stage from 0x%X and 0x%X\n",
            VA_IN_STAGE, VA_PAUSED);
}
