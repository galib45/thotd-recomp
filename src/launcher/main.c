/*
 * main.c - the launcher window, drawn with CUI (https://github.com/yappologistic/CUI).
 *
 * Pick the disc image (.cue) and the game folder, choose the platform to build for, then:
 *   Recompile   extracts the game from the disc, patches the exe, lifts it to C and builds it for
 *               the platform (src/launcher/pipeline.c).
 *   Launch game runs the built recompiler on the game folder's thotd.exe.
 *   Stop game   ends the running game.
 * Requirements lists the build tools found on this machine, with their versions, and how to
 * install the ones that are missing. Show log opens every line the steps printed.
 *
 * The window runs on the UI thread. The steps run on a worker thread and write their lines to a
 * shared list; each frame, the UI copies the new lines into its log view. The paths and the
 * target are remembered in the config file (config.c) and written when they change.
 */
#include <stdio.h>
#include <string.h>
#include <time.h>

#include <cui/cui.h>
#include <cui/cui_app.h>

#include "config.h"
#include "pipeline.h"
#include "tools.h"
#if defined(THOTD_PORTAL)
#include "portal.h"
#endif

/* The project root, set by the build (build.zig, or CMakeLists.txt). */
#ifndef THOTD_ROOT
#define THOTD_ROOT "."
#endif

#define LOG_LINES 20000
#define LOG_TEXT_BYTES (4u << 20)

static cui_log_line log_lines[LOG_LINES];
static char log_text[LOG_TEXT_BYTES];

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

/* The launcher's colours: the logo's red and black. A theme change resets the colour tokens, so
 * this runs every frame after the theme is chosen. Dark: black surfaces with the red accent.
 * Light: CUI's light surfaces with the red accent. */
static void brand_colors(cui_ctx *ui) {
    cui_theme *t = cui_theme_get(ui);
    bool dark = cui_get_theme_mode(ui) == CUI_THEME_DARK;

    t->colors[CUI_TOKEN_ACCENT] = CUI_RGB(0xE31837);
    t->colors[CUI_TOKEN_ACCENT_STRONG] = CUI_RGB(0xB8122D);
    t->colors[CUI_TOKEN_ACCENT_FOREGROUND] = CUI_RGB(0xFFFFFF);
    t->colors[CUI_TOKEN_ACCENT_SUBTLE] = dark ? CUI_RGB(0x3A0D14) : CUI_RGB(0xFDE8EC);
    t->colors[CUI_TOKEN_FOCUS_RING] = CUI_RGB(0xE31837);
    t->colors[CUI_TOKEN_CONTROL_ON] = CUI_RGB(0xE31837);
    t->colors[CUI_TOKEN_CONTROL_THUMB_ON] = CUI_RGB(0xFFFFFF);
    t->colors[CUI_TOKEN_CONTROL_GLYPH] = CUI_RGB(0xFFFFFF);   /* the text on a primary button */

    if (dark) {
        t->colors[CUI_TOKEN_BACKGROUND] = CUI_RGB(0x0A0A0A);
        t->colors[CUI_TOKEN_SURFACE] = CUI_RGB(0x141414);
        t->colors[CUI_TOKEN_SURFACE_RAISED] = CUI_RGB(0x1E1E1E);
        t->colors[CUI_TOKEN_SURFACE_MUTED] = CUI_RGB(0x111111);
        t->colors[CUI_TOKEN_FOREGROUND] = CUI_RGB(0xF2F2F2);
        t->colors[CUI_TOKEN_TEXT_SECONDARY] = CUI_RGB(0xB3B3B3);
        t->colors[CUI_TOKEN_TEXT_MUTED] = CUI_RGB(0x8A8A8A);
        t->colors[CUI_TOKEN_BORDER] = CUI_RGB(0x343434);
        t->colors[CUI_TOKEN_BORDER_SUBTLE] = CUI_RGB(0x262626);
    }
}

/* The platforms this machine can build for: a Linux host builds for Linux and Android; a Windows
 * host for Windows (with zig), Android, and Linux under WSL (with WSL). */
static int available_targets(const tool_info *t, int n, target_t *out) {
    int k = 0;
#if defined(_WIN32)
    if (tools_has(t, n, "zig")) out[k++] = TGT_WINDOWS;
    out[k++] = TGT_ANDROID;
    if (tools_has(t, n, "WSL")) out[k++] = TGT_WSL;
#else
    (void)t;
    (void)n;
    out[k++] = TGT_LINUX;
    out[k++] = TGT_ANDROID;
#endif
    return k;
}

/* Draws a multi-line hint, one text line per line of the hint. */
static void hint_lines(cui_ctx *ui, const char *hint) {
    char buf[TOOL_HINT_MAX];
    snprintf(buf, sizeof buf, "%s", hint);
    char *line = buf;
    while (line) {
        char *nl = strchr(line, '\n');
        if (nl) *nl = '\0';
        if (*line) cui_text(ui, line, .color = CUI_COLOR_TEXT_MUTED);
        line = nl ? nl + 1 : NULL;
    }
}

int main(void) {
    pipeline_init();
    cui_app *app = cui_app_create(&(cui_app_desc){
        .title = "THOTD Recomp",
        .app_id = "thotd-recomp",    /* Linux: the .desktop file's name (assets/linux), for the taskbar icon */
        .width = 900,
        .height = 640,
        .min_width = 720,
        .min_height = 480,
        .follow_system_theme = true,
    });
    if (!app) return 1;

    char default_game[1100];
    snprintf(default_game, sizeof default_game, "%s/game", THOTD_ROOT);
    launcher_cfg_t cfg, saved;
    cfg_load(&cfg, default_game);
    saved = cfg;

    cui_log_buffer log;
    cui_log_init(&log, log_lines, LOG_LINES, log_text, sizeof log_text);
    int synced = 0;
    bool show_log = false, show_req = false;
    int theme_last = -2;      /* what the system said last: -2 not asked yet */

    /* The tool check runs on a thread (tools.c), so the window opens at once. Until it finishes,
     * the build target shows the saved one and cannot be changed; then the list is the targets
     * this machine can build for. */
    tool_info tools[TOOLS_MAX];
    int ntools = 0;
    bool tools_ready = false;
    tools_start_check(cfg.android_sdk, cfg.java);
    target_t target = target_from_name(cfg.target, TGT_LINUX);
    target_t avail[4] = { target };
    int navail = 1;
    int tsel = 0;

    cui_texture logo = 0;
    int logo_w = 0, logo_h = 0;
    bool logo_tried = false;

    while (cui_app_frame(app)) {
        cui_ctx *ui = cui_app_ui(app);
#if defined(THOTD_PORTAL)
        follow_system_theme(ui, &theme_last);
#endif
        brand_colors(ui);
        if (!tools_ready && tools_poll(tools, TOOLS_MAX, &ntools)) {
            tools_ready = true;
            navail = available_targets(tools, ntools, avail);
            for (int i = 0; i < navail; i++) if (avail[i] == target) tsel = i;
            target = avail[tsel];
        }
        if (!tools_ready) cui_request_wakeup(ui, 0.2f);   /* show the result as soon as it is ready */
        if (!logo_tried) {
            logo_tried = true;
            char logo_path[1100];
            snprintf(logo_path, sizeof logo_path, "%s/assets/launcher-logo.png", THOTD_ROOT);
            logo = cui_image_load(ui, logo_path, &logo_w, &logo_h);
        }

        char status[512];
        int failed = 0, busy = 0;
        pipe_status(status, sizeof status, &failed, &busy);
        sync_log(&log, &synced);
        bool running = pipe_game_running();
        if (busy || running) cui_request_wakeup(ui, 0.1f);   /* keep the status and log current */

        char recomp[1100];
        pipe_recomp_path(THOTD_ROOT, target, recomp, sizeof recomp);
        bool can_launch = !busy && !running && target != TGT_ANDROID && file_exists(recomp);

        cui_column(ui, .pad = 20, .gap = 12, .width = CUI_FILL, .height = CUI_FILL) {
            cui_row(ui, .gap = 12, .align = CUI_ALIGN_CENTER) {
                if (logo) cui_image_ex(ui, logo, &(cui_image_opts){ .width = CUI_PX(48), .height = CUI_PX(48) });
                cui_column(ui, .gap = 0) {
                    cui_text(ui, "THOTD Recomp", .font = CUI_FONT_DISPLAY, .size = 22);
                    cui_text(ui, "The House of the Dead, static recompilation", .color = CUI_COLOR_TEXT_MUTED);
                }
                cui_spacer(ui);
                cui_text(ui, "Build for");
                int idx = tsel;
                const char *items[4];
                for (int i = 0; i < navail; i++) items[i] = target_label(avail[i]);
                if (cui_select_ex(ui, "target", items, navail, &idx,
                                  &(cui_select_opts){ .width = CUI_PX(180), .disabled = busy || !tools_ready })) {
                    tsel = idx;
                    target = avail[tsel];
                }
            }

            cui_text(ui, "CUE file");
            cui_row(ui, .gap = 8, .align = CUI_ALIGN_CENTER) {
                cui_input(ui, "cue-path", cfg.cue, sizeof cfg.cue,
                          .placeholder = "Choose the disc image (.cue)",
                          .disabled = busy, .clearable = true);
                if (cui_button(ui, "Browse...###cue-browse", .disabled = busy)) {
                    char out[1024];
                    if (choose(app, false, "Choose the disc image", "CD image (.cue)", "cue", out, sizeof out))
                        snprintf(cfg.cue, sizeof cfg.cue, "%s", out);
                }
            }
            cui_text(ui, "Game folder");
            cui_row(ui, .gap = 8, .align = CUI_ALIGN_CENTER) {
                cui_input(ui, "game-dir", cfg.game, sizeof cfg.game,
                          .placeholder = "The folder the game is set up in",
                          .disabled = busy, .clearable = true);
                if (cui_button(ui, "Browse...###game-browse", .disabled = busy)) {
                    char out[1024];
                    if (choose(app, true, "Choose the game folder", NULL, NULL, out, sizeof out))
                        snprintf(cfg.game, sizeof cfg.game, "%s", out);
                }
            }
            if (target == TGT_ANDROID) {
                cui_text(ui, "Android SDK folder (empty: ANDROID_HOME)");
                cui_row(ui, .gap = 8, .align = CUI_ALIGN_CENTER) {
                    cui_input(ui, "android-sdk", cfg.android_sdk, sizeof cfg.android_sdk,
                              .placeholder = "The Android SDK folder", .disabled = busy, .clearable = true);
                    if (cui_button(ui, "Browse...###sdk-browse", .disabled = busy)) {
                        char out[1024];
                        if (choose(app, true, "Choose the Android SDK folder", NULL, NULL, out, sizeof out))
                            snprintf(cfg.android_sdk, sizeof cfg.android_sdk, "%s", out);
                    }
                }
                cui_text(ui, "JDK 17 or newer (empty: JAVA_HOME, or java on the PATH)");
                cui_row(ui, .gap = 8, .align = CUI_ALIGN_CENTER) {
                    cui_input(ui, "java-home", cfg.java, sizeof cfg.java,
                              .placeholder = "The JDK folder", .disabled = busy, .clearable = true);
                    if (cui_button(ui, "Browse...###java-browse", .disabled = busy)) {
                        char out[1024];
                        if (choose(app, true, "Choose the JDK folder", NULL, NULL, out, sizeof out))
                            snprintf(cfg.java, sizeof cfg.java, "%s", out);
                    }
                }
            }

            /* PCRECOMP_GEN_OPT: the generated code optimised. On by default; it is what makes the game
             * run at full speed, and what makes the build long. */
            {
                bool opt = cfg.gen_opt != 0;
                if (cui_checkbox(ui, "Optimise the recompiled code", &opt, .disabled = busy,
                                 .description = opt ? "The game runs at full speed. The build takes much longer (a long "
                                                      "first build; changing this option rebuilds all of the code)."
                                                    : "Quick to build, but the game runs slowly. For testing builds only."))
                    cfg.gen_opt = opt ? 1 : 0;
            }

            cui_row(ui, .gap = 8) {
                if (cui_button(ui, "Recompile", .variant = CUI_BUTTON_PRIMARY, .disabled = busy))
                    pipe_recompile(THOTD_ROOT, cfg.cue, cfg.game, target, cfg.android_sdk, cfg.java, cfg.gen_opt);
                if (cui_button(ui, "Launch game", .disabled = !can_launch))
                    pipe_launch(THOTD_ROOT, cfg.game, target);
                if (cui_button(ui, "Stop game", .variant = CUI_BUTTON_DANGER, .disabled = !running))
                    pipe_stop_game();
                if (cui_button(ui, show_req ? "Hide requirements" : "Requirements"))
                    show_req = !show_req;
                if (cui_button(ui, show_log ? "Hide log" : "Show log"))
                    show_log = !show_log;
            }

            if (show_req) {
                /* fills the space left above the status bar, and scrolls when the list is longer */
                cui_scroll(ui, .id = "req-scroll", .height = CUI_FILL, .gap = 6) {
                    cui_text(ui, "Build tools on this machine");
                    if (!tools_ready) cui_text(ui, "Checking...", .color = CUI_COLOR_TEXT_MUTED);
                    for (int i = 0; i < ntools; i++) {
                        cui_row(ui, .gap = 12, .align = CUI_ALIGN_CENTER) {
                            cui_text(ui, tools[i].found ? "[found]" : "[missing]", .width = CUI_PX(90),
                                     .color = tools[i].found ? CUI_COLOR_SUCCESS : CUI_COLOR_DANGER);
                            cui_text(ui, tools[i].name, .width = CUI_PX(150));
                            cui_text(ui, tools[i].found ? tools[i].version : "not installed");
                        }
                        if (!tools[i].found && tools[i].hint[0]) hint_lines(ui, tools[i].hint);
                    }
                    cui_text(ui, "After installing a tool, restart the launcher to check again.", .color = CUI_COLOR_TEXT_MUTED);
                }
            } else if (show_log) {
                cui_log_view(ui, "full-log", &log, .height = -1);
            } else {
                cui_spacer(ui);
            }

            cui_status_bar(ui, "status") {
                cui_status_bar_text(ui, status, .tone = failed ? CUI_TONE_DANGER : CUI_TONE_NEUTRAL);
                cui_status_bar_spacer(ui);
                if (busy) cui_status_bar_progress(ui, 0.0f, .indeterminate = true);
            }
        }

        /* the paths and the target are remembered: written when they change */
        if (strcmp(cfg.cue, saved.cue) || strcmp(cfg.game, saved.game) || strcmp(cfg.android_sdk, saved.android_sdk) ||
            strcmp(cfg.java, saved.java) || strcmp(target_name(target), cfg.target) || cfg.gen_opt != saved.gen_opt) {
            snprintf(cfg.target, sizeof cfg.target, "%s", target_name(target));
            cfg_save(&cfg);
            saved = cfg;
        }
    }

    cui_app_destroy(app);
    return 0;
}
