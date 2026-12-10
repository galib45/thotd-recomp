# =============================================================================
# thotd_recomp - House of the Dead (1998) static recompilation.
#
# One build for both hosts, chosen by the platform:
#
#   Windows (MSVC, 32-bit): the lifted game on pcrecomp's native32 host. Its Win32
#     calls go to the real Windows. Sources: src/windows/, src/common/,
#     pcrecomp's native32 and recomp32 runtime.
#       cmake -S . -B build-win -G "Visual Studio 17 2022" -A Win32
#       cmake --build build-win --config Release
#
#   Linux (gcc or clang, 64-bit): the lifted game on pcrecomp's win32hle (Win32 on
#     libc, POSIX and SDL2). Sources: src/linux/, src/common/, pcrecomp's win32hle.
#       cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
#       cmake --build build
#
# Both need the generated code first (uv run python run_lift.py; README) and the game files
# in game/ (the launcher makes it from the disc). The lift reads work/thotd_nocd.exe; the guest image keeps its VAs
# at 0x00400000.
# =============================================================================

cmake_minimum_required(VERSION 3.20)

project(thotd_recomp VERSION 0.1.0 LANGUAGES C)

set(CMAKE_C_STANDARD 17)

set(PCRECOMP "${CMAKE_SOURCE_DIR}/pcrecomp" CACHE PATH "pcrecomp checkout")
set(RECOMP32 "${PCRECOMP}/runtime/recomp32")

# Shared by both hosts: the trace, the Watcom setjmp shim, the game's file
# helpers and the gamebios logic (src/common/).
set(COMMON_SOURCES
    src/common/trace.c
    src/common/watcom_setjmp.c
    src/common/game_files.c
    src/common/gamebios.c
    src/common/cdmusic.c         # the CD music: the game's MCI command strings, from Music\TrackNN.wav
)

# -----------------------------------------------------------------------------
# The launcher (src/launcher): sets up game\ from a PC CD image (.cue + .bin).
# Plain C with no libraries, built on both platforms. Its disc reader (disc.c)
# is what a GUI will call too.
# -----------------------------------------------------------------------------
add_executable(thotd_launcher src/launcher/main.c src/launcher/disc.c)
target_include_directories(thotd_launcher PRIVATE src/launcher)

# -----------------------------------------------------------------------------
# Windows: native32
# -----------------------------------------------------------------------------
if(WIN32)
    if(CMAKE_CL_64)
        message(FATAL_ERROR "The Windows build is 32-bit: use -A Win32")
    endif()

    set(NATIVE32 "${PCRECOMP}/runtime/native32")

    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded")   # /MT: static CRT, as pcrecomp's probes

    add_executable(thotd_recomp
        src/windows/main.c           # boot: find the exe, native32 map / bind / run
        src/windows/gamebios.c       # gamebios.dll's four imports as native32 shims
        src/windows/display.c        # the desktop's display mode, put back on exit
        src/windows/ddraw_window.c   # --windowed: the exclusive 640x480x8 in a window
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

# -----------------------------------------------------------------------------
# Linux: win32hle
# -----------------------------------------------------------------------------
else()
    # win32hle: every .c under runtime/win32hle except the selftests, which bring their own main.
    file(GLOB HLE_SOURCES "${PCRECOMP}/runtime/win32hle/*.c")
    list(FILTER HLE_SOURCES EXCLUDE REGEX "_selftest\\.c$")

    add_executable(thotd_recomp
        src/linux/main.c             # boot: win32hle map / bind / run
        src/linux/gamebios.c         # gamebios.dll's four imports as win32hle shims
        src/linux/eh_host.c          # landing-pad runtime (recomp_eh_push/pop/owner/resume)
        src/linux/music.c            # the CD music on its own SDL audio device
        src/linux/host_shims.c       # win32hle imports pcrecomp lacks (GetClipCursor)
        src/linux/watcom_sections.c  # Watcom section-data fix, run after pcrecomp's PE map
        ${COMMON_SOURCES}
        ${HLE_SOURCES}
    )

    target_include_directories(thotd_recomp PRIVATE
        ${RECOMP32}
        ${PCRECOMP}/runtime/win32hle
    )

    find_package(PkgConfig REQUIRED)
    pkg_check_modules(SDL2 REQUIRED sdl2)
    pkg_check_modules(SDL2_TTF REQUIRED SDL2_ttf)

    target_include_directories(thotd_recomp PRIVATE ${SDL2_INCLUDE_DIRS} ${SDL2_TTF_INCLUDE_DIRS})
    target_link_libraries(thotd_recomp PRIVATE ${SDL2_LIBRARIES} ${SDL2_TTF_LIBRARIES} pthread m)
endif()

# -----------------------------------------------------------------------------
# Both: the lifted code (src/recomp/gen), compiled unoptimised, and the project's
# own include folders. src/common/ holds the headers both hosts share.
# -----------------------------------------------------------------------------
include(${PCRECOMP}/cmake/pcrecomp_gen.cmake)
pcrecomp_gen_sources(thotd_recomp)

target_include_directories(thotd_recomp PRIVATE
    src
    src/common
    src/recomp
    src/recomp/gen
)
