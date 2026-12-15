//! Build the game (thotd_recomp) and the launcher (thotd_launcher) with zig, on Windows and on Linux.
//! The target is the host: Windows builds the 32-bit Windows game (x86-windows-gnu, pcrecomp's native32);
//! Linux builds the Linux game (SDL2, pcrecomp's win32hle). CMakeLists.txt does the same with CMake and
//! is still what the Android build uses (scripts/build_android.py).
//!
//!   zig build -Drelease                    both, into zig-out (--prefix build/<platform> for the launcher's folder)
//!   zig build recomp -Drelease             the game only (it needs the lift: src/recomp/gen)
//!   zig build launcher -Drelease           the launcher only
//!   -Dgen-opt=false                        the generated code at -O0 (fast to build, slow to play)
//!   -Dtrace=true                           the call-trace hooks (--calltrace FILE)
//!
//! Linux needs the development packages of SDL2, SDL2_ttf, X11 and dbus-1 (found with pkg-config).
const std = @import("std");

/// The renderer writers (docs/research/native-2x-review.md). Their calls are redirected to the host's
/// wrapper by a rename on each generated file that calls a writer but does not define it.
const writers = [_][]const u8{ "sub_0058830D", "sub_005894EC", "sub_00589E40", "sub_0058AB88", "sub_0058B5AC" };

const common_src = [_][]const u8{
    "src/common/trace.c",      "src/common/watcom_setjmp.c", "src/common/game_files.c",
    "src/common/gamebios.c",   "src/common/cdmusic.c",       "src/common/hotkeys.c",
    "src/common/nxcore.c",     "src/common/capcore.c",       "src/common/framedump.c",
    "src/common/replaycore.c", "src/common/ovdraw.c",
};
const windows_src = [_][]const u8{
    "src/windows/main.c",     "src/windows/gamebios.c", "src/windows/display.c",
    "src/windows/ddraw_window.c", "src/windows/input.c", "src/windows/ovtext.c",
    "src/windows/hostmenu.c", "src/windows/hostpanel.c", "src/windows/writers.c",
    "third_party/pcrecomp/runtime/recomp32/image_loader.c",
    "third_party/pcrecomp/runtime/recomp32/recomp_trace.c",
};
const linux_src = [_][]const u8{
    "src/linux/main.c",      "src/linux/gamebios.c",  "src/linux/eh_host.c",
    "src/linux/music.c",     "src/linux/host_shims.c", "src/linux/hotkeys.c",
    "src/linux/hostmenu.c",  "src/linux/hostpanel.c", "src/linux/watcom_sections.c",
    "src/linux/calltrace.c", "src/linux/framedump.c", "src/linux/nxrender.c",
};
const cui_src = [_][]const u8{
    "cui_core.c",      "cui_theme.c",     "cui_draw.c",       "cui_text.c",       "cui_layout.c",
    "cui_widgets.c",   "cui_controls.c",  "cui_textedit.c",   "cui_overlay.c",    "cui_data.c",
    "cui_charts.c",    "cui_extras.c",    "cui_actions.c",    "cui_pickers.c",    "cui_disclosure.c",
    "cui_loading.c",   "cui_grid.c",      "cui_treetable.c",  "cui_code.c",       "cui_markdown.c",
    "cui_editor.c",    "cui_diff.c",      "cui_tools.c",      "cui_hex.c",        "cui_social.c",
    "cui_media.c",     "cui_planning.c",  "cui_chrome.c",     "cui_dock.c",       "cui_viz.c",
    "cui_motion.c",    "cui_ai.c",        "cui_voice.c",      "cui_image.c",      "cui_nodes.c",
    "cui_flame.c",     "cui_curves.c",    "cui_timeline.c",   "cui_dials.c",      "cui_month.c",
    "cui_strings.c",   "cui_devtools.c",  "cui_graph.c",      "cui_devpanels.c",  "cui_regex.c",
    "cui_devviews.c",  "cui_instrument.c", "cui_canvas.c",    "cui_tour.c",       "cui_photo.c",
    "cui_creative.c",  "cui_files.c",     "cui_terminal.c",   "cui_emoji.c",      "cui_font_data.c",
    "cui_inflate.c",   "render/cui_render_sw.c", "render/cui_render_gl.c",
    "platform/cui_app.c", "platform/cui_dialogs.c",
};

pub fn build(b: *std.Build) !void {
    const arena = b.graph.arena;
    const io = b.graph.io;
    const windows = b.graph.host.result.os.tag == .windows;
    // A baseline CPU, not the build machine's: the exe runs on other PCs. x86's baseline is the
    // Pentium 4 (SSE2), so doubles stay 64-bit as the lifted x87 code expects.
    const target = if (windows)
        b.resolveTargetQuery(.{ .cpu_arch = .x86, .os_tag = .windows, .abi = .gnu, .cpu_model = .baseline })
    else
        b.resolveTargetQuery(.{ .cpu_model = .baseline });
    const optimize = b.standardOptimizeOption(.{ .preferred_optimize_mode = .ReleaseFast });
    const gen_opt = b.option(bool, "gen-opt", "optimise the generated C (slow to build, fast to play; default on)") orelse true;
    const trace = b.option(bool, "trace", "build the call-trace hooks (--calltrace FILE)") orelse false;

    // ------------------------------------------------------------------ the game
    const recomp = b.addExecutable(.{
        .name = "thotd_recomp",
        // No UBSan (zig's default in Debug): the lifted code reads guest memory through misaligned
        // double* and uint32_t*, as x86 allows, and UBSan stops the game at the first one.
        .root_module = b.createModule(.{ .target = target, .optimize = optimize, .link_libc = true, .sanitize_c = .off }),
    });
    const rm = recomp.root_module;
    if (trace) rm.addCMacro("RECOMP_TRACE", "1");
    for ([_][]const u8{ "src", "src/common", "src/recomp", "src/recomp/gen", "third_party/pcrecomp/runtime/recomp32" }) |inc|
        rm.addIncludePath(b.path(inc));

    var host_flags: std.ArrayList([]const u8) = .empty;
    try host_flags.appendSlice(arena, &.{ "-w", "-fwrapv", "-D_CRT_SECURE_NO_WARNINGS" });
    var gen_flags: std.ArrayList([]const u8) = .empty;
    try gen_flags.appendSlice(arena, &.{ "-w", "-fwrapv" });
    if (!gen_opt) try gen_flags.append(arena, "-O0"); // the last -O wins
    var renames: std.ArrayList([]const u8) = .empty; // for generated files that call a writer

    if (windows) {
        // pcrecomp's native32 is MSVC-style C: __asm blocks, __declspec(naked) and (thread). clang
        // takes them with these flags; the _MSC_VER define passes native32.c's guard, and the shim
        // keeps mingw's unions anonymous as MSVC's headers have them.
        try host_flags.appendSlice(arena, &.{
            "-fms-extensions",                 "-fasm-blocks",     "-DWIN32", "-D_WINDOWS",
            "-DRECOMP_FLAT_MEMORY",            "-D_MSC_VER=1944",  "-D_M_IX86=600",
            "-include",                        "src/windows/zig/zig_msvc_compat.h",
        });
        try gen_flags.appendSlice(arena, host_flags.items[3..]);
        rm.addIncludePath(b.path("src/windows/zig/intrin")); // before clang's own intrin.h
        rm.addIncludePath(b.path("third_party/pcrecomp/runtime/native32"));
        for (writers) |w| try renames.append(arena, b.fmt("-D{s}=nx_{s}", .{ w, w }));
        rm.addCSourceFiles(.{ .files = &(windows_src ++ common_src), .flags = host_flags.items });
        // native32.c without the SLP vectoriser: it kept native_bridge's saved TEB stack bounds in xmm0
        // across the __asm call into Windows, which clobbers xmm0 (clang's MS-style asm counts only the
        // registers the asm names); the TEB got garbage and the game died in CreateWindowExA.
        rm.addCSourceFiles(.{
            .files = &.{"third_party/pcrecomp/runtime/native32/native32.c"},
            .flags = try std.mem.concat(arena, []const u8, &.{ host_flags.items, &.{"-fno-slp-vectorize"} }),
        });
        rm.addWin32ResourceFile(.{ .file = b.path("assets/app.rc") });
        for ([_][]const u8{ "user32", "gdi32", "ole32", "advapi32", "winmm", "shell32" }) |lib| rm.linkSystemLibrary(lib, .{});
        recomp.subsystem = .windows;
        recomp.entry = .{ .symbol_name = "mainCRTStartup" };
        recomp.image_base = 0x60000000; // the game's image is mapped at 0x00400000; the host stays away
        recomp.linker_dynamicbase = false;
        recomp.stack_size = 0x40000; // the main thread's stack below 0x00400000 (CMakeLists.txt)
    } else {
        // The linker's --wrap, which CMakeLists.txt uses, is not in zig's build system. The same
        // redirects as renames at compile time: each caller is compiled with X renamed to __wrap_X,
        // and the file that defines __wrap_X with __real_X renamed to X.
        const wrapped_calls = [_][]const u8{
            "-DSDL_RenderPresent=__wrap_SDL_RenderPresent", // src/linux/overlay.c
            "-Dclock_gettime=__wrap_clock_gettime",          // src/linux/replay.c, the virtual clock
            "-Dtime=__wrap_time",
        };
        rm.addIncludePath(b.path("third_party/pcrecomp/runtime/win32hle"));
        for (writers) |w| try renames.append(arena, b.fmt("-D{s}=__wrap_{s}", .{ w, w }));
        const callers = try std.mem.concat(arena, []const u8, &.{ host_flags.items, &wrapped_calls });
        rm.addCSourceFiles(.{ .files = &(linux_src ++ common_src), .flags = callers });
        rm.addCSourceFiles(.{ .files = try listC(b, "third_party/pcrecomp/runtime/win32hle", "_selftest.c"), .flags = callers });
        rm.addCSourceFiles(.{ .files = &.{"src/linux/overlay.c"}, .flags = try std.mem.concat(arena, []const u8, &.{
            host_flags.items, &.{ "-D__real_SDL_RenderPresent=SDL_RenderPresent", "-Dclock_gettime=__wrap_clock_gettime", "-Dtime=__wrap_time" },
        }) });
        rm.addCSourceFiles(.{ .files = &.{"src/linux/replay.c"}, .flags = try std.mem.concat(arena, []const u8, &.{
            host_flags.items, &.{ "-D__real_clock_gettime=clock_gettime", "-D__real_time=time", "-DSDL_RenderPresent=__wrap_SDL_RenderPresent" },
        }) });
        var real: std.ArrayList([]const u8) = .empty;
        for (writers) |w| try real.append(arena, b.fmt("-D__real_{s}={s}", .{ w, w }));
        rm.addCSourceFiles(.{ .files = &.{"src/linux/capture.c"}, .flags = try std.mem.concat(arena, []const u8, &.{
            host_flags.items, &wrapped_calls, real.items,
        }) });
        for ([_][]const u8{ "SDL2", "SDL2_ttf", "pthread", "m" }) |lib| rm.linkSystemLibrary(lib, .{});
    }

    // The lifted code. Each file that calls a writer but does not define it gets the renames (above);
    // the definer is found by its definition line, so a new lift that moves the writers still works.
    const gen_dir = "src/recomp/gen";
    var gen_plain: std.ArrayList([]const u8) = .empty;
    var gen_renamed: std.ArrayList([]const u8) = .empty;
    for (try listC(b, gen_dir, "recomp_part.c")) |file| {
        b.dependOnFileContents(b.path(file));
        const text = try b.root.root_dir.handle.readFileAlloc(io, b.pathJoin(&.{ b.root.sub_path, file }), arena, .unlimited);
        var defines = false;
        for (writers) |w| {
            if (std.mem.indexOf(u8, text, b.fmt("\nvoid {s}(void) {{", .{w})) != null) defines = true;
        }
        try (if (defines) &gen_plain else &gen_renamed).append(arena, file);
    }
    if (gen_plain.items.len + gen_renamed.items.len == 0)
        std.log.warn("{s} has no generated C: run the lift first (the launcher's Recompile)", .{gen_dir});
    rm.addCSourceFiles(.{ .files = gen_plain.items, .flags = gen_flags.items });
    rm.addCSourceFiles(.{ .files = gen_renamed.items, .flags = try std.mem.concat(arena, []const u8, &.{ gen_flags.items, renames.items }) });

    // ------------------------------------------------------------------ the launcher
    const launcher = b.addExecutable(.{
        .name = "thotd_launcher",
        .root_module = b.createModule(.{ .target = target, .optimize = optimize, .link_libc = true }),
    });
    const lm = launcher.root_module;
    lm.addIncludePath(b.path("src/launcher"));
    lm.addIncludePath(b.path("third_party/CUI/include"));
    // The project folder, for the launcher's pipeline (forward slashes: it is a C string).
    const root = b.pathJoin(&.{ b.root.root_dir.path orelse ".", b.root.sub_path });
    std.mem.replaceScalar(u8, root, '\\', '/');
    lm.addCMacro("THOTD_ROOT", b.fmt("\"{s}\"", .{root}));
    var cui: std.ArrayList([]const u8) = .empty;
    for (cui_src) |f| try cui.append(arena, b.fmt("third_party/CUI/src/{s}", .{f}));
    const launcher_src = [_][]const u8{ "src/launcher/main.c", "src/launcher/pipeline.c", "src/launcher/disc.c", "src/launcher/config.c", "src/launcher/tools.c" };
    lm.addCSourceFiles(.{ .files = &launcher_src, .flags = &.{ "-w", "-D_CRT_SECURE_NO_WARNINGS" } });
    if (windows) {
        try cui.appendSlice(arena, &.{ "third_party/CUI/src/platform/cui_app_win32.c", "third_party/CUI/src/platform/cui_win32_composition.c" });
        lm.addWin32ResourceFile(.{ .file = b.path("assets/app.rc") });
        for ([_][]const u8{ "user32", "gdi32", "opengl32", "shell32", "imm32", "dwmapi", "comdlg32", "ole32" }) |lib| lm.linkSystemLibrary(lib, .{});
        launcher.subsystem = .windows;
        launcher.entry = .{ .symbol_name = "mainCRTStartup" };
    } else {
        try cui.append(arena, "third_party/CUI/src/platform/cui_app_x11.c");
        // The desktop's file chooser and colour scheme, through xdg-desktop-portal (D-Bus).
        lm.addCSourceFiles(.{ .files = &.{"src/launcher/portal.c"}, .flags = &.{"-w"} });
        lm.addCMacro("THOTD_PORTAL", "1");
        for ([_][]const u8{ "x11", "dbus-1", "dl", "pthread", "m" }) |lib| lm.linkSystemLibrary(lib, .{});
    }
    lm.addCSourceFiles(.{ .files = cui.items, .flags = &.{ "-w", "-D_CRT_SECURE_NO_WARNINGS" } });

    // Installed straight into the prefix (the launcher's build folder: build/<platform>), side by side.
    const install_recomp = b.addInstallArtifact(recomp, .{ .dest_dir = .{ .override = .prefix } });
    const install_launcher = b.addInstallArtifact(launcher, .{ .dest_dir = .{ .override = .prefix } });
    b.getInstallStep().dependOn(&install_recomp.step);
    b.getInstallStep().dependOn(&install_launcher.step);
    b.step("recomp", "build the game (thotd_recomp)").dependOn(&install_recomp.step);
    b.step("launcher", "build the launcher (thotd_launcher)").dependOn(&install_launcher.step);
}

/// The .c files in `dir` (relative to the project), sorted, except those ending in `skip`.
/// The configure step reruns when the folder's entries change.
fn listC(b: *std.Build, dir: []const u8, skip: []const u8) ![]const []const u8 {
    const io = b.graph.io;
    b.dependOnDirectoryContents(b.path(dir));
    var list: std.ArrayList([]const u8) = .empty;
    var d = b.root.root_dir.handle.openDir(io, b.pathJoin(&.{ b.root.sub_path, dir }), .{ .iterate = true }) catch |e| switch (e) {
        error.FileNotFound => return list.items,
        else => return e,
    };
    defer d.close(io);
    var it = d.iterate();
    while (try it.next(io)) |e| {
        if (e.kind != .file or !std.mem.endsWith(u8, e.name, ".c") or std.mem.endsWith(u8, e.name, skip)) continue;
        try list.append(b.graph.arena, b.fmt("{s}/{s}", .{ dir, e.name }));
    }
    std.mem.sort([]const u8, list.items, {}, struct {
        fn lt(_: void, x: []const u8, y: []const u8) bool {
            return std.mem.lessThan(u8, x, y);
        }
    }.lt);
    return list.items;
}
