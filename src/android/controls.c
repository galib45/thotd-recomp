/*
 * controls.c - the on-screen controls (Compose: android/.../Ui.kt) as the game's mouse and keys.
 *
 * The game's cursor (the hand in menus, the crosshair in a stage) is its own: the sum of the mouse
 * movement it reads from DirectInput, held inside the screen; it never asks where the pointer is
 * (seen on the desktop under Xvfb, docs/research/android-port-plan.md). The game keeps two such sums.
 * The input code (0x5782A4) adds each read's movement to the dwords at 0x12FDB90/0x12FDB94, held to
 * 0..639 x 0..479; the main loop (0x420DD5) adds the same movement, scaled by the screen over the view
 * (0xC64A2C/0xC64A00, both 640 here), to the dwords at 0xD5A97C/0xD5A980, held to the view less 3
 * (0..637 x 0..477). The second is the one drawn and aimed with. They start at different places and
 * stop at different edges, so whenever only one of them is held at an edge they drift apart. Steering
 * the first left the hand stopped short at a random x and y, until a push into the opposite edge held
 * the hand and closed the gap again (docs/research/android-cursor-report.md). So a finger's place on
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
#include <math.h>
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
#define VA_CURSOR_X 0xD5A97Cu    /* the cursor the game draws and aims with, game pixels (see the top) */
#define VA_CURSOR_Y 0xD5A980u
#define VA_DI_X     0x12FDB90u   /* the input code's own sum (see the top); not drawn */
#define VA_DI_Y     0x12FDB94u
#define VA_HAND_OFF 0x5CE8E8u    /* the main loop's skip of the hand's update (0x420DEF); diag only: 0 in a stage too */
#define VA_GUN_X    0xD9F5E0u    /* a stage's crosshair, player 1: int16, centred, 0x4358CC */
#define VA_GUN_Y    0xD9F5E2u    /* int16, y up */
#define GUN_W 496                /* its units across the screen (the 1/496 at 0x5A1B62), held to +-248 */
#define GUN_H 384                /* and down it (the 1/384 at 0x5A1B66), held to +-192 */
#define VA_SCREEN_W 0xC64A2Cu    /* the main loop scales the movement by screen / view */
#define VA_SCREEN_H 0xC64A30u
#define VA_VIEW_W   0xC64A00u
#define VA_VIEW_H   0xC64A04u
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

/* Typed text (the soft keyboard, for the high-score name): characters from the UI thread, pressed one
 * at a time on the game's thread, each held TYPE_HOLD_MS and let go TYPE_GAP_MS before the next, as
 * keys from a keyboard (hle_input_key: the window's messages, WM_CHAR, and DirectInput all see them). */
#define TYPE_MAX 64
#define TYPE_HOLD_MS 60
#define TYPE_GAP_MS 40
#define VK_SHIFT_L 0xA0u
#define SCAN_SHIFT_L 0x2Au
static int g_type[TYPE_MAX];                      /* under g_mx */
static int g_ntype;
static int g_typing;                              /* 0 idle, 1 a key down, 2 the gap after it */
static uint32_t g_type_vk, g_type_scan, g_type_at;
static int g_type_shift;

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

void controls_type(int c) {
    pthread_mutex_lock(&g_mx);
    if (g_ntype < TYPE_MAX) g_type[g_ntype++] = c;
    pthread_mutex_unlock(&g_mx);
}

/* A character as a key: the virtual key, its set-1 scan code, and whether Shift goes with it (US
 * layout). 8 is Backspace, 13 Enter. 0: no such key. */
static int key_of(int c, uint32_t *vk, uint32_t *scan, int *shift) {
    static const char row1[] = "qwertyuiop", row2[] = "asdfghjkl", row3[] = "zxcvbnm";
    *shift = 0;
    if (c >= 'A' && c <= 'Z') *shift = 1, c += 'a' - 'A';
    if (c >= 'a' && c <= 'z') {
        const char *p;
        *vk = (uint32_t)(c - 'a' + 'A');
        if ((p = strchr(row1, c))) *scan = 0x10u + (uint32_t)(p - row1);
        else if ((p = strchr(row2, c))) *scan = 0x1Eu + (uint32_t)(p - row2);
        else p = strchr(row3, c), *scan = 0x2Cu + (uint32_t)(p - row3);
        return 1;
    }
    if (c >= '1' && c <= '9') { *vk = (uint32_t)c, *scan = 0x02u + (uint32_t)(c - '1'); return 1; }
    switch (c) {
    case '0':  *vk = '0', *scan = 0x0B; return 1;
    case ' ':  *vk = 0x20, *scan = 0x39; return 1;
    case '.':  *vk = 0xBE, *scan = 0x34; return 1;
    case '-':  *vk = 0xBD, *scan = 0x0C; return 1;
    case '!':  *vk = '1', *scan = 0x02, *shift = 1; return 1;
    case 8:    *vk = 0x08, *scan = 0x0E; return 1;
    case 13:   *vk = VK_RETURN, *scan = 0x1C; return 1;
    default:   return 0;
    }
}

/* Once a pass: the next typed key down, up, or the gap after it. */
static void type_step(uint32_t now) {
    if (g_typing == 1) {
        if (now - g_type_at < TYPE_HOLD_MS) return;
        hle_input_key(0, g_type_vk, g_type_scan);
        if (g_type_shift) hle_input_key(0, VK_SHIFT_L, SCAN_SHIFT_L);
        g_typing = 2, g_type_at = now;
        return;
    }
    if (g_typing == 2 && now - g_type_at < TYPE_GAP_MS) return;
    g_typing = 0;
    for (;;) {
        int c = -1;
        pthread_mutex_lock(&g_mx);
        if (g_ntype) {
            c = g_type[0];
            memmove(g_type, g_type + 1, sizeof g_type[0] * (size_t)--g_ntype);
        }
        pthread_mutex_unlock(&g_mx);
        if (c < 0) return;
        if (!key_of(c, &g_type_vk, &g_type_scan, &g_type_shift)) continue;   /* not a key the game has */
        if (g_type_shift) hle_input_key(1, VK_SHIFT_L, SCAN_SHIFT_L);
        hle_input_key(1, g_type_vk, g_type_scan);
        g_typing = 1, g_type_at = now;
        return;
    }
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

static int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

/* A stage, not paused: the hand stands still and the crosshair is the cursor (see the top). */
static int in_stage(void) { return MEM32(VA_IN_STAGE) == 1 && MEM32(VA_PAUSED) != 1; }

static void gun(int *u, int *v) { *u = (int16_t)MEM16(VA_GUN_X), *v = (int16_t)MEM16(VA_GUN_Y); }

/* Game pixels to the crosshair's units and back (0 the centre, y up). */
static void px_to_gun(int x, int y, int *u, int *v) {
    int gw, gh;
    game_size(&gw, &gh);
    *u = clampi((int)lroundf((float)(x - gw / 2) * GUN_W / gw), -GUN_W / 2, GUN_W / 2);
    *v = clampi((int)lroundf((float)(gh / 2 - y) * GUN_H / gh), -GUN_H / 2, GUN_H / 2);
}

/* The cursor that is live now, in game pixels. */
static void cursor(int *x, int *y) {
    if (in_stage()) {
        int gw, gh, u, v;
        game_size(&gw, &gh);
        gun(&u, &v);
        *x = clampi(gw / 2 + (int)lroundf((float)u * gw / GUN_W), 0, gw - 1);
        *y = clampi(gh / 2 - (int)lroundf((float)v * gh / GUN_H), 0, gh - 1);
        return;
    }
    *x = (int)MEM32(VA_CURSOR_X), *y = (int)MEM32(VA_CURSOR_Y);
}

/* The last x and y the cursor can reach: the main loop holds the hand to the view less 3
 * (0x420E9C); the crosshair covers the screen. */
static void cursor_max(int *mx, int *my) {
    int gw, gh, vw = (int)MEM32(VA_VIEW_W), vh = (int)MEM32(VA_VIEW_H);
    game_size(&gw, &gh);
    if (in_stage()) { *mx = gw - 1, *my = gh - 1; return; }
    if (vw < 16 || vw > 4096) vw = gw;
    if (vh < 16 || vh > 4096) vh = gh;
    *mx = vw - 3, *my = vh - 3;
}

/* A stage: the movement that takes the crosshair to the target (x, y game pixels), 0,0 once there.
 * Each frame the crosshair adds the read's movement times 1.25 * screen / GUN_W (x) and minus
 * 1.25 * screen / GUN_H (y), cut to whole units (0x436125, the rounding at 0x562400 chops). So a
 * count is at least one unit, and the nearest count of the rest never passes the target. */
static int gun_motion(int tx, int ty, int *dx, int *dy) {
    int u, v, tu, tv, sw = (int)MEM32(VA_SCREEN_W), sh = (int)MEM32(VA_SCREEN_H);
    if (sw <= 0 || sw > 4096) sw = 640;
    if (sh <= 0 || sh > 4096) sh = 480;
    float kx = 1.25f * sw / GUN_W, ky = 1.25f * sh / GUN_H;
    gun(&u, &v);
    px_to_gun(tx, ty, &tu, &tv);
    int du = tu - u, dv = tv - v;
    *dx = du ? (du > 0 ? 1 : -1) * (int)fmaxf(1.0f, roundf(fabsf((float)du) / kx)) : 0;
    *dy = dv ? (dv > 0 ? -1 : 1) * (int)fmaxf(1.0f, roundf(fabsf((float)dv) / ky)) : 0;
    return *dx || *dy;
}

/* The live cursor is at the target (the crosshair: in its own units, which game pixels do not
 * always land on). */
static int at_target(int x, int y) {
    if (in_stage()) { int dx, dy; return !gun_motion(g_tx, g_ty, &dx, &dy); }
    return x == g_tx && y == g_ty;
}

/* Move the cursor by dx, dy of its own pixels: the main loop adds the read movement times screen /
 * view, so send the inverse (1:1 at 640 and 640). */
static void move_cursor(int dx, int dy) {
    int sw = (int)MEM32(VA_SCREEN_W), vw = (int)MEM32(VA_VIEW_W);
    int sh = (int)MEM32(VA_SCREEN_H), vh = (int)MEM32(VA_VIEW_H);
    if (sw > 0 && vw > 0 && sw != vw) dx = dx * vw / sw;
    if (sh > 0 && vh > 0 && sh != vh) dy = dy * vh / sh;
    hle_input_motion(dx, dy);
}

static void aim(int phase, float fx, float fy) {
    int gw, gh, mx, my;
    game_size(&gw, &gh);
    cursor_max(&mx, &my);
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
            if (x < 0 || y < 0 || x > mx || y > my) x = g_tx, y = g_ty;   /* not readable: the last target */
            g_base_x = x, g_base_y = y, g_f0x = fx, g_f0y = fy;
            g_finger = 1, g_misses = 0, g_moves = 0;
            g_tx = x, g_ty = y;                       /* a tap without a slide keeps it here */
            return;
        }
        g_tx = clampi(g_base_x + (int)((fx - g_f0x) * gw + (fx > g_f0x ? 0.5f : -0.5f)), 0, mx);
        g_ty = clampi(g_base_y + (int)((fy - g_f0y) * gh + (fy > g_f0y ? 0.5f : -0.5f)), 0, my);
        g_aiming = 1;
        return;
    }
    if (fx < 0) fx = 0;
    if (fx > 1) fx = 1;
    if (fy < 0) fy = 0;
    if (fy > 1) fy = 1;
    g_tx = clampi((int)(fx * (gw - 1) + 0.5f), 0, mx), g_ty = clampi((int)(fy * (gh - 1) + 0.5f), 0, my);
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
    int x, y, gw, gh, mx, my;
    cursor(&x, &y);
    game_size(&gw, &gh);
    cursor_max(&mx, &my);
    /* pcrecomp's own cursor (the place its window messages and clicks carry) starts at 0,0 and is
     * held by its own edges: keep it on the game's, so a click lands where the hand is. The raw
     * movement (what DirectInput reads) is not changed by this. */
    if (x >= 0 && y >= 0 && x <= mx && y <= my) hle_input_cursor(x, y);
    if (g_homing) {                                       /* fallback: pushed to 0,0 a frame ago */
        if (g_frames == g_sent_frame) return;
        move_cursor(g_tx, g_ty);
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
    int stage = in_stage();
    /* DIAG (temporary): while the cursor is off its target, log its state every 30 frames */
    if (!at_target(x, y)) {
        static unsigned dbg_frame, dbg_n;
        if (dbg_n < 400 && g_frames - dbg_frame >= 30) {
            int rx, ry, u, v;
            hle_input_raw(&rx, &ry);
            gun(&u, &v);
            dbg_frame = g_frames, dbg_n++;
            fprintf(stderr, "[diag] %s cursor %d,%d (hand %d,%d gun %d,%d input sum %d,%d) target %d,%d max %d,%d "
                    "sent %d (%d,%d @%u) misses %d homing %d finger %d raw %d,%d handoff %u di %u frame %u\n",
                    stage ? "stage" : "menu", x, y, (int)MEM32(VA_CURSOR_X), (int)MEM32(VA_CURSOR_Y), u, v,
                    (int)MEM32(VA_DI_X), (int)MEM32(VA_DI_Y), g_tx, g_ty, mx, my, g_sent, g_sent_x, g_sent_y,
                    g_sent_frame, g_misses, g_homing, g_finger, rx, ry, MEM32(VA_HAND_OFF), MEM32(0xDA0B58u), g_frames);
        }
    }
    if (stage) {                                          /* the crosshair: no corner (it is the hand's) */
        int dx, dy;
        g_misses = 0;
        if (!gun_motion(g_tx, g_ty, &dx, &dy)) {          /* there */
            if (!g_finger) g_aiming = 0;
            return;
        }
        hle_input_motion(dx, dy);
        g_sent = 1, g_sent_x = x, g_sent_y = y, g_sent_frame = g_frames;
        return;
    }
    int known = x >= 0 && y >= 0 && x <= mx && y <= my;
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
    move_cursor(g_tx - x, g_ty - y);
    g_sent = 1, g_sent_x = x, g_sent_y = y, g_sent_frame = g_frames;
}

/* Shoot fires once the cursor is at the target (or after a few frames, should it not get there). */
static int aim_settled(void) {
    if (g_relative && !g_homing) return 1;                /* Drag: it fires where the crosshair is */
    if (!g_aiming || g_homing) return !g_homing;
    int x, y;
    cursor(&x, &y);
    return at_target(x, y) || g_frames - g_shoot_frame > 8;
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
    type_step(now);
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
