# =============================================================================
# thotd - The House of the Dead (1998): the launcher and the static recompilation.
#
# One build folder per platform, Ninja everywhere. Debug and release share a folder: configure
# again with another -DCMAKE_BUILD_TYPE. Folders:
#   build/linux    a native Linux build        build/wsl      the same, under WSL
#   build/windows  the Windows build           build/android  the Android APK (scripts/build_android.py)
#
#   cmake -S . -B build/linux -G Ninja -DCMAKE_BUILD_TYPE=Release
#   cmake --build build/linux                          # the launcher (the default target)
#   ./build/linux/thotd_launcher                       # Windows: build\windows\thotd_launcher.exe
#   cmake --build build/linux --target thotd_recomp    # the game's recompiled build (the launcher does this too)
#
# The launcher configures and builds in the folder it runs from, so it lands beside it.
#
# The launcher runs the recompile steps (extract, patch, lift, build) itself.
#
# Dependencies are git submodules (run `git submodule update --init --recursive`):
#   third_party/pcrecomp/  the recompiler runtime and lifter (sp00nznet/pcrecomp)
#   third_party/CUI  the launcher's window (yappologistic/CUI)
# Update both to their newest commits with: cmake --build build --target update_deps
#
# Windows: the game is 32-bit, so build from an "x86 Native Tools Command Prompt for VS".
# Linux: the launcher needs libdbus-1 and the X11 headers; thotd_recomp also needs SDL2
# and SDL2_ttf (without them only the launcher is configured).
# =============================================================================

cmake_minimum_required(VERSION 3.20)

project(thotd VERSION 0.1.0 LANGUAGES C)

set(CMAKE_C_STANDARD 17)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)   # build/compile_commands.json, for clangd (see .clangd)

get_filename_component(THOTD_ROOT_DIR "${CMAKE_SOURCE_DIR}" ABSOLUTE)
file(TO_CMAKE_PATH "${THOTD_ROOT_DIR}" THOTD_ROOT_DIR)

set(PCRECOMP "${CMAKE_SOURCE_DIR}/third_party/pcrecomp")   # a plain variable: a cached old path would win over this line
set(RECOMP32 "${PCRECOMP}/runtime/recomp32")

# Android (android/, scripts/build_android.py): only the game, as libmain.so for SDL's
# activity. The launcher, CUI and the lifter stay on the desktop.
if(ANDROID)
    set(THOTD_ANDROID ON)
else()
    set(THOTD_ANDROID OFF)
endif()

# -----------------------------------------------------------------------------
# Submodules: say so early and clearly if they are missing.
# -----------------------------------------------------------------------------
if(NOT THOTD_ANDROID AND NOT EXISTS "${CMAKE_SOURCE_DIR}/third_party/CUI/CMakeLists.txt")
    message(FATAL_ERROR "third_party/CUI is empty: run  git submodule update --init --recursive")
endif()

find_package(Threads REQUIRED)

# -----------------------------------------------------------------------------
# The launcher (default target). CUI is its window; see third_party/CUI.
# -----------------------------------------------------------------------------
if(NOT THOTD_ANDROID)
set(CUI_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(CUI_BUILD_TESTS OFF CACHE BOOL "" FORCE)
add_subdirectory(third_party/CUI)

add_executable(thotd_launcher
    src/launcher/main.c           # the window
    src/launcher/pipeline.c       # the recompile steps and the game launch, on a worker thread
    src/launcher/disc.c           # the disc image reader (also used by the steps)
    src/launcher/config.c         # the remembered paths and target
    src/launcher/tools.c          # the build tools found on this machine
)
target_include_directories(thotd_launcher PRIVATE src/launcher)
target_compile_definitions(thotd_launcher PRIVATE THOTD_ROOT="${THOTD_ROOT_DIR}")
target_link_libraries(thotd_launcher PRIVATE cui::cui Threads::Threads)
cui_app_target(thotd_launcher)   # Windows: no console window
if(WIN32)
    # The executable's icon (assets/app.rc: assets/app.ico, made from assets/logo.svg). RC is enabled
    # here only on Windows: a Linux host has no resource compiler.
    enable_language(RC)
    target_sources(thotd_launcher PRIVATE assets/app.rc)
endif()

if(UNIX AND NOT APPLE)
    # The desktop's file chooser and colour scheme, through xdg-desktop-portal (D-Bus).
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(DBUS REQUIRED IMPORTED_TARGET dbus-1)
    target_sources(thotd_launcher PRIVATE src/launcher/portal.c)
    target_link_libraries(thotd_launcher PRIVATE PkgConfig::DBUS)
    target_compile_definitions(thotd_launcher PRIVATE THOTD_PORTAL=1)
endif()

# Target to refresh both submodules to their newest commits (explicit, never automatic).
add_custom_target(update_deps
    COMMAND git -C "${CMAKE_SOURCE_DIR}" submodule update --init --remote --recursive
    COMMENT "Updating pcrecomp and CUI to their newest commits"
    VERBATIM)
endif()   # NOT THOTD_ANDROID

# -----------------------------------------------------------------------------
# The recompiled game (--target thotd_recomp). Not built by default: it needs the
# generated code (the lift) and the game files. Needs pcrecomp.
# -----------------------------------------------------------------------------
if(NOT EXISTS "${PCRECOMP}/cmake/pcrecomp_gen.cmake")
    message(STATUS "pcrecomp is empty: thotd_recomp is not configured (run  git submodule update --init --recursive)")
    return()
endif()

set(COMMON_SOURCES
    src/common/trace.c
    src/common/watcom_setjmp.c
    src/common/game_files.c
    src/common/gamebios.c
    src/common/cdmusic.c         # the CD music: the game's MCI command strings, from Music\TrackNN.wav
    src/common/hotkeys.c         # F11 fullscreen, F10 overlay (FPS), Ctrl+G mouse grab: state and text
    src/common/nxcore.c          # native N x: the polygons recorded, rasterized on a worker thread
    src/common/capcore.c         # the renderer writers' wrapper, statistics and one-frame capture
    src/common/framedump.c       # THOTD_DUMP=<folder>: the game's own frames, for pixel comparisons
    src/common/replaycore.c      # THOTD_REPLAY=<script>: the script and the virtual clock
    src/common/ovdraw.c          # the F10 box and the F9 panel, drawn into a buffer each host shows
)

if(WIN32)
    if(CMAKE_CL_64)
        message(FATAL_ERROR "The game is 32-bit: configure from an x86 Native Tools Command Prompt")
    endif()

    set(NATIVE32 "${PCRECOMP}/runtime/native32")
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded")   # /MT: static CRT, as pcrecomp's probes

    add_executable(thotd_recomp EXCLUDE_FROM_ALL
        src/windows/main.c           # boot: find the exe, native32 map / bind / run
        src/windows/gamebios.c       # gamebios.dll's four imports as native32 shims
        src/windows/display.c        # the desktop's display mode, put back on exit
        src/windows/ddraw_window.c   # --windowed: the exclusive 640x480x8 in a window; the frame, N x, F10, F9
        src/windows/input.c          # the game's input: blocked under the F9 panel, or THOTD_REPLAY's
        src/windows/ovtext.c         # the F10 box's and the F9 panel's text, in the system font (GDI)
        src/windows/hostmenu.c       # the host's settings (window, native scale, filter), saved in %APPDATA%
        src/windows/hostpanel.c      # F9: the settings panel's state and keys
        src/windows/writers.c        # the renderer writers' entry points (nx_sub_*, see below)
        assets/app.rc               # the executable's icon
        ${COMMON_SOURCES}
        ${NATIVE32}/native32.c       # #includes eh32.c (recomp_eh_*), seh32.c, ...
        ${RECOMP32}/image_loader.c
        ${RECOMP32}/recomp_trace.c
    )

    target_include_directories(thotd_recomp PRIVATE ${NATIVE32} ${RECOMP32})

    # Guest VAs are host addresses (native32 maps each image at its own base);
    # the globals hold the registers (no RECOMP_LOCAL_REGS: watcom_setjmp.c needs them).
    target_compile_definitions(thotd_recomp PRIVATE
        RECOMP_FLAT_MEMORY
        _CRT_SECURE_NO_WARNINGS
    )

    # The host is not at the game's base: no ASLR, and a base away from 0x00400000
    # (the guest image lives there). The main thread's stack is small (256 KB) so
    # Windows places it below 0x00400000: a 16 MB one took 0x00400000-0x01400000,
    # the game image's own range, and the host's frames overwrote the game's data.
    # The lifted code runs on a 16 MB thread created after the map (src/windows/main.c).
    # A Windows-subsystem program: started from a console it gets no console
    # window of its own (a console program's pseudo-console window showed up
    # beside the game). main() still runs (/ENTRY:mainCRTStartup); its log
    # lines go to the parent shell's console when there is one (src/windows/main.c).
    target_link_options(thotd_recomp PRIVATE
        /BASE:0x60000000 /FIXED:NO /DYNAMICBASE:NO /NXCOMPAT /STACK:0x40000
        /SUBSYSTEM:WINDOWS /ENTRY:mainCRTStartup
    )

    target_link_libraries(thotd_recomp PRIVATE user32 gdi32 ole32 advapi32 winmm shell32)

    # Debug symbols (a .pdb beside the exe) so a debugger shows the lifted sub_XXXXXXXX names.
    target_compile_options(thotd_recomp PRIVATE /Zi)
    target_link_options(thotd_recomp PRIVATE /DEBUG)

else()
    # win32hle: every .c under runtime/win32hle except the selftests, which bring their own main.
    file(GLOB HLE_SOURCES "${PCRECOMP}/runtime/win32hle/*.c")
    list(FILTER HLE_SOURCES EXCLUDE REGEX "_selftest\\.c$")

    # The SDL host. Linux builds it as a program; Android as libmain.so with src/android/main.c
    # in front (SDL's activity calls SDL_main there, which calls the Linux main renamed below).
    set(SDL_HOST_SOURCES
        src/linux/main.c             # boot: win32hle map / bind / run
        src/linux/gamebios.c         # gamebios.dll's four imports as win32hle shims
        src/linux/eh_host.c          # landing-pad runtime (recomp_eh_push/pop/owner/resume)
        src/linux/music.c            # the CD music on its own SDL audio device
        src/linux/host_shims.c       # win32hle imports pcrecomp lacks (GetClipCursor)
        src/linux/hotkeys.c          # the host keys: F11, F10 overlay, Ctrl+G grab (over pcrecomp's screen hooks)
        src/linux/hostmenu.c         # the host's settings (window size, native scale, filter)
        src/linux/hostpanel.c        # F9: the host settings panel, drawn in the game window (input by an event filter)
        src/linux/overlay.c          # the F10 overlay, drawn by a wrap of SDL_RenderPresent (see the link option below)
        src/linux/watcom_sections.c  # Watcom section-data fix, run after pcrecomp's PE map
        src/linux/calltrace.c        # --calltrace FILE (live with -DRECOMP_TRACE=ON; pcrecomp's recomp_trace.c is Windows-only)
        src/linux/framedump.c        # THOTD_DUMP=<folder>: the game's own frames, for pixel comparisons
        src/linux/replay.c           # THOTD_REPLAY=<script>: virtual clock and scripted input (deterministic runs)
        src/linux/capture.c          # the renderer writers' records (link-time wrap; THOTD_CAPLOG=1 logs)
        src/linux/nxrender.c         # THOTD_NATIVE=<N>: the game's polygons re-rendered at N x (native resolution)
        ${COMMON_SOURCES}
        ${HLE_SOURCES}
    )

    if(THOTD_ANDROID)
        # SDL2 and SDL2_ttf from source (scripts/build_android.py passes the folders), both
        # shared: SDL's Java activity loads libSDL2.so, libSDL2_ttf.so, then libmain.so.
        if(NOT SDL2_SRC OR NOT SDL2_TTF_SRC)
            message(FATAL_ERROR "Android: set SDL2_SRC and SDL2_TTF_SRC (scripts/build_android.py does)")
        endif()
        set(SDL_SHARED ON CACHE BOOL "" FORCE)
        set(SDL_STATIC OFF CACHE BOOL "" FORCE)
        set(SDL_TEST OFF CACHE BOOL "" FORCE)
        add_subdirectory("${SDL2_SRC}" sdl2)
        set(BUILD_SHARED_LIBS ON)
        set(SDL2TTF_SAMPLES OFF CACHE BOOL "" FORCE)
        set(SDL2TTF_INSTALL OFF CACHE BOOL "" FORCE)
        set(SDL2TTF_VENDORED ON CACHE BOOL "" FORCE)
        add_subdirectory("${SDL2_TTF_SRC}" sdl2_ttf)
        set(BUILD_SHARED_LIBS OFF)
        # The sources include <SDL2/SDL_ttf.h>; SDL_ttf's own tree has it at its top.
        configure_file("${SDL2_TTF_SRC}/SDL_ttf.h" "${CMAKE_BINARY_DIR}/ttfinc/SDL2/SDL_ttf.h" COPYONLY)

        add_library(thotd_recomp SHARED
            src/android/main.c       # SDL_main: unpacks the game, logcat, then the Linux boot
            src/android/bundle.c     # the game data packed in the APK, unpacked on the first start
            src/android/bridge.c     # the Compose screens (android/.../Ui.kt) and the native side (JNI)
            src/android/audio_mix.c  # the CD music mixed into the effects device (SDL2 on Android plays one)
            src/android/controls.c   # the on-screen joystick and buttons as the game's mouse and keys
            src/launcher/disc.c      # the launcher's .cue/.bin reader
            ${SDL_HOST_SOURCES})
        set_target_properties(thotd_recomp PROPERTIES OUTPUT_NAME main)
        # src/linux/main.c's main() becomes thotd_host_main, called by src/android/main.c.
        set_source_files_properties(src/linux/main.c PROPERTIES COMPILE_DEFINITIONS main=thotd_host_main)
        target_include_directories(thotd_recomp PRIVATE
            ${RECOMP32}
            ${PCRECOMP}/runtime/win32hle
            "${CMAKE_BINARY_DIR}/sdl2/include"           # <SDL2/SDL.h> (SDL copies its headers here)
            "${CMAKE_BINARY_DIR}/ttfinc"
            src/launcher                                  # disc.h
            src/android)                                  # controls.h (hotkeys.c)
        target_link_libraries(thotd_recomp PRIVATE SDL2::SDL2 SDL2_ttf log android m)
        # 16 KB page devices (Android 15+) need 16 KB-aligned segments. The audio device's
        # open goes to src/android/audio_mix.c, which adds the CD music to its callback.
        target_link_options(thotd_recomp PRIVATE -Wl,-z,max-page-size=16384
            -Wl,--wrap=SDL_OpenAudioDevice)
    else()
        find_package(PkgConfig QUIET)
        pkg_check_modules(SDL2 sdl2)
        pkg_check_modules(SDL2_TTF SDL2_ttf)
        if(NOT SDL2_FOUND OR NOT SDL2_TTF_FOUND)
            message(STATUS "SDL2 and SDL2_ttf are needed for thotd_recomp: only the launcher is configured")
            return()
        endif()
        add_executable(thotd_recomp EXCLUDE_FROM_ALL ${SDL_HOST_SOURCES})
        target_include_directories(thotd_recomp PRIVATE
            ${RECOMP32}
            ${PCRECOMP}/runtime/win32hle
            ${SDL2_INCLUDE_DIRS}
            ${SDL2_TTF_INCLUDE_DIRS}
        )
        target_link_libraries(thotd_recomp PRIVATE ${SDL2_LIBRARIES} ${SDL2_TTF_LIBRARIES} pthread m)
    endif()
    # Calls to SDL_RenderPresent (pcrecomp's screen.c makes them) go to __wrap_SDL_RenderPresent
    # in src/linux/overlay.c, which draws the overlay first and calls the real one. No change
    # to pcrecomp is needed.
    target_link_options(thotd_recomp PRIVATE -Wl,--wrap=SDL_RenderPresent
        -Wl,--wrap=clock_gettime -Wl,--wrap=time    # the virtual clock (src/linux/replay.c)
        # the renderer writers, wrapped for capture (src/linux/capture.c, native-2x-review.md Gate 0)
        -Wl,--wrap=sub_0058830D -Wl,--wrap=sub_005894EC -Wl,--wrap=sub_00589E40
        -Wl,--wrap=sub_0058AB88 -Wl,--wrap=sub_0058B5AC)
endif()

# The lifted code (src/recomp/gen) is compiled unoptimised unless PCRECOMP_GEN_OPT is on, and that
# is what makes the game slow. A Release folder optimises it by default: the first build of the
# generated code then takes a long time, after that only changed files rebuild. Debug stays fast to
# build. -DPCRECOMP_GEN_OPT=ON/OFF on the command line wins (the launcher passes it on every
# configure, from its "Optimise the recompiled code" box). A folder configured before this default
# existed may have OFF cached: pass -DPCRECOMP_GEN_OPT=ON once.
if(CMAKE_BUILD_TYPE STREQUAL "Release" AND NOT DEFINED CACHE{PCRECOMP_GEN_OPT})
    set(PCRECOMP_GEN_OPT ON CACHE BOOL "optimise the generated C (slow to compile)")
endif()

# The lifted code (src/recomp/gen), and the project's own include folders.
include(${PCRECOMP}/cmake/pcrecomp_gen.cmake)
pcrecomp_gen_sources(thotd_recomp)

# The renderer writers on Windows. MSVC's linker has no --wrap, so each generated file that calls
# a writer but does not define it is compiled with sub_X renamed to nx_sub_X: its calls, and the
# dispatch table's entries, reach src/windows/writers.c, which calls the original. The file that
# defines the writers keeps their names (a call inside it is not wrapped, as with --wrap). The
# definers are found by their definition line, so a new lift that moves them still works.
if(WIN32)
    set(THOTD_WRITERS sub_0058830D sub_005894EC sub_00589E40 sub_0058AB88 sub_0058B5AC)
    set(_renames "")
    foreach(_w ${THOTD_WRITERS})
        list(APPEND _renames "${_w}=nx_${_w}")
    endforeach()
    set(_renamed 0)
    foreach(_src ${PCRECOMP_GEN_SOURCES})
        file(STRINGS "${_src}" _defines REGEX "^void sub_(0058830D|005894EC|00589E40|0058AB88|0058B5AC)\\(void\\) {")
        if(NOT _defines)
            set_property(SOURCE "${_src}" APPEND PROPERTY COMPILE_DEFINITIONS ${_renames})
            math(EXPR _renamed "${_renamed} + 1")
        endif()
    endforeach()
    message(STATUS "thotd_recomp: the renderer writers' calls renamed in ${_renamed} generated files")
endif()

# A trace build (-DRECOMP_TRACE=ON): the lifted code calls recomp_trace_enter at every function
# entry, for --calltrace FILE (src/linux/calltrace.c; pcrecomp's recomp_trace.c on Windows). It
# changes every generated file, so the whole lift rebuilds; configure again without it after.
option(RECOMP_TRACE "build the lifted code with the call-trace hooks (--calltrace)" OFF)
if(RECOMP_TRACE)
    target_compile_definitions(thotd_recomp PRIVATE RECOMP_TRACE)
endif()

target_include_directories(thotd_recomp PRIVATE
    src
    src/common
    src/recomp
    src/recomp/gen
)
