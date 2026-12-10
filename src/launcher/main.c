/*
 * main.c - the launcher window, drawn with CUI (https://github.com/yappologistic/CUI).
 *
 * Pick the disc image (.cue) and the game folder, then:
 *   Recompile   extracts the game from the disc, patches the exe, lifts it to C
 *               and builds the recompiler (src/launcher/pipeline.c).
 *   Launch game runs the built recompiler on the game folder's thotd.exe.
 * The status bar shows the current step. Show log opens every line the steps printed.
 *
 * The window runs on the UI thread. The steps run on a worker thread and write
 * their lines to a shared list; each frame, the UI copies the new lines into its log view.
 */
#include <stdio.h>
#include <time.h>

#include <cui/cui.h>
#include <cui/cui_app.h>

#include "pipeline.h"
#if defined(THOTD_PORTAL)
#include "portal.h"
#endif

/* The project root, set by CMake (CMakeLists.txt). */
#ifndef THOTD_ROOT
#define THOTD_ROOT "."
#endif

#define LOG_LINES 20000
#define LOG_TEXT_BYTES (4u << 20)

static cui_log_line log_lines[LOG_LINES];
static char log_text[LOG_TEXT_BYTES];

static char cue_path[1024];
static char game_dir[1024];

static bool file_exists(const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    fclose(f);
    return true;
}

/* Copies the lines the steps wrote since the last frame into the log view. */
static void sync_log(cui_log_buffer *log, int *synced) {
    log_lock();
    int n = log_count();
    for (int i = *synced; i < n; i++) cui_log_append_text(log, CUI_LOG_INFO, 0.0, log_line(i), -1);
    *synced = n;
    log_unlock();
}

/* The desktop's own chooser: the xdg-desktop-portal on Linux, CUI's native dialog
 * elsewhere (and on Linux when the portal cannot be reached). */
static bool choose(cui_app *app, bool folder, const char *title, const char *filter_name, const char *filter_ext,
                   char *out, size_t cap) {
#if defined(THOTD_PORTAL)
    char err[512] = "";
    int r = portal_choose(folder ? PORTAL_OPEN_FOLDER : PORTAL_OPEN_FILE, title, filter_name, filter_ext,
                          out, cap, err, sizeof err);
    if (r == 1) return true;
    if (r == 0) return false;   /* cancelled */
    fprintf(stderr, "launcher: the file chooser portal is not available (%s); using the built-in chooser\n", err);
#endif
    cui_file_dialog_opts o = {
        .kind = folder ? CUI_FILE_FOLDER : CUI_FILE_OPEN,
        .title = title,
        .filter_name = filter_name,
        .filter = filter_ext,
    };
    return cui_app_file_dialog(app, &o, out, cap);
}

#if defined(THOTD_PORTAL)
/* CUI reads the system theme only from GTK_THEME on X11, so the launcher asks the
 * portal every two seconds and switches the theme when the setting changes. */
static void follow_system_theme(cui_ctx *ui, int *last) {
    static time_t next;
    time_t now = time(NULL);
    if (now < next) return;
    next = now + 2;
    int dark = portal_color_scheme();
    if (dark < 0 || dark == *last) return;
    *last = dark;
    cui_set_theme(ui, dark ? CUI_THEME_DARK : CUI_THEME_LIGHT);
}
#endif

static void browse_cue(cui_app *app) {
    char out[1024];
    if (choose(app, false, "Choose the disc image", "CD image (.cue)", "cue", out, sizeof out))
        snprintf(cue_path, sizeof cue_path, "%s", out);
}

static void browse_game(cui_app *app) {
    char out[1024];
    if (choose(app, true, "Choose the game folder", NULL, NULL, out, sizeof out))
        snprintf(game_dir, sizeof game_dir, "%s", out);
}

int main(void) {
    pipeline_init();
    cui_app *app = cui_app_create(&(cui_app_desc){
        .title = "The House of the Dead: recompilation launcher",
        .width = 900,
        .height = 600,
        .min_width = 720,
        .min_height = 480,
        .follow_system_theme = true,
    });
    if (!app) return 1;

    snprintf(game_dir, sizeof game_dir, "%s/game", THOTD_ROOT);
    char recomp[1100];
    pipe_recomp_path(THOTD_ROOT, recomp, sizeof recomp);

    cui_log_buffer log;
    cui_log_init(&log, log_lines, LOG_LINES, log_text, sizeof log_text);
    int synced = 0;
    bool show_log = false;
    int theme_last = -2;      /* what the system said last: -2 not asked yet */

    while (cui_app_frame(app)) {
        cui_ctx *ui = cui_app_ui(app);
#if defined(THOTD_PORTAL)
        follow_system_theme(ui, &theme_last);
#endif

        char status[512];
        int failed = 0, busy = 0;
        pipe_status(status, sizeof status, &failed, &busy);
        sync_log(&log, &synced);
        if (busy) cui_request_wakeup(ui, 0.1f);   /* keep the status and log current while a step runs */
        bool can_launch = !busy && file_exists(recomp);

        cui_column(ui, .pad = 20, .gap = 12, .width = CUI_FILL, .height = CUI_FILL) {
            cui_text(ui, "CUE file");
            cui_row(ui, .gap = 8, .align = CUI_ALIGN_CENTER) {
                cui_input(ui, "cue-path", cue_path, sizeof cue_path,
                          .placeholder = "Choose the disc image (.cue)",
                          .disabled = busy, .clearable = true);
                if (cui_button(ui, "Browse...###cue-browse", .disabled = busy)) browse_cue(app);
            }
            cui_text(ui, "Game folder");
            cui_row(ui, .gap = 8, .align = CUI_ALIGN_CENTER) {
                cui_input(ui, "game-dir", game_dir, sizeof game_dir,
                          .placeholder = "The folder the game is set up in",
                          .disabled = busy, .clearable = true);
                if (cui_button(ui, "Browse...###game-browse", .disabled = busy)) browse_game(app);
            }
            cui_row(ui, .gap = 8) {
                if (cui_button(ui, "Recompile", .variant = CUI_BUTTON_PRIMARY, .disabled = busy))
                    pipe_recompile(THOTD_ROOT, cue_path, game_dir);
                if (cui_button(ui, "Launch game", .disabled = !can_launch))
                    pipe_launch(THOTD_ROOT, game_dir);
                if (cui_button(ui, show_log ? "Hide log" : "Show log"))
                    show_log = !show_log;
            }
            if (show_log) cui_log_view(ui, "full-log", &log, .height = -1);
            else cui_spacer(ui);

            cui_status_bar(ui, "status") {
                cui_status_bar_text(ui, status, .tone = failed ? CUI_TONE_DANGER : CUI_TONE_NEUTRAL);
                cui_status_bar_spacer(ui);
                if (busy) cui_status_bar_progress(ui, 0.0f, .indeterminate = true);
            }
        }
    }

    cui_app_destroy(app);
    return 0;
}
