# =============================================================================
# thotd_recomp - House of the Dead (1998) static recompilation (Linux, no Wine)
#
# Host: pcrecomp/runtime/win32hle (Win32 HLE on libc/POSIX/SDL2), 64-bit
# "based" guest memory (the guest's 4 GB as one host block; 32-bit flat mode
# would need i386 SDL2, which this system lacks). Guest images keep their VAs:
#   game/thotd_nocd.exe   at 0x00400000 (CD check patched to FIXED)
#   work/gamebios.dll     at 0x02000000 (rebased; device driver stubbed)
# Generated C is compiled unoptimised via pcrecomp_gen.cmake.
# =============================================================================

cmake_minimum_required(VERSION 3.20)

project(thotd_recomp VERSION 0.1.0 LANGUAGES C)

set(CMAKE_C_STANDARD 17)

set(PCRECOMP "${CMAKE_SOURCE_DIR}/pcrecomp" CACHE PATH "pcrecomp checkout")

# -----------------------------------------------------------------------------
# Executable
# -----------------------------------------------------------------------------

set(RUNTIME_SOURCES
    src/main.c
    src/watcom_sections.c   # Watcom section-data fix, run after pcrecomp's PE map
    src/eh_host.c           # landing-pad runtime (recomp_eh_push/pop/owner/resume)
    src/watcom_setjmp.c     # Watcom __longjmp host shim (thotd_watcom_longjmp)
    src/trace.c             # THOTD_TRACE_SJ setjmp/longjmp trace
    src/gamebios_shim.c     # gamebios.dll's four imports as host shims (no DLL needed)
)

add_executable(thotd_recomp ${RUNTIME_SOURCES})

# The win32hle host + shim layer: every .c under runtime/win32hle except the
# selftests, which bring their own main.
file(GLOB HLE_SOURCES "${PCRECOMP}/runtime/win32hle/*.c")
list(FILTER HLE_SOURCES EXCLUDE REGEX "_selftest\\.c$")
target_sources(thotd_recomp PRIVATE ${HLE_SOURCES})

# Generated recompiled code (exe + gamebios), compiled -O0 -w -fwrapv.
include(${PCRECOMP}/cmake/pcrecomp_gen.cmake)
pcrecomp_gen_sources(thotd_recomp)

target_include_directories(thotd_recomp PRIVATE
    src
    src/recomp
    src/recomp/gen
    ${PCRECOMP}/runtime/recomp32
    ${PCRECOMP}/runtime/win32hle
)

# -----------------------------------------------------------------------------
# Libraries
# -----------------------------------------------------------------------------

find_package(PkgConfig REQUIRED)
pkg_check_modules(SDL2 REQUIRED sdl2)
pkg_check_modules(SDL2_TTF REQUIRED SDL2_ttf)

target_include_directories(thotd_recomp PRIVATE
    ${SDL2_INCLUDE_DIRS}
    ${SDL2_TTF_INCLUDE_DIRS}
)
target_link_libraries(thotd_recomp PRIVATE
    ${SDL2_LIBRARIES}
    ${SDL2_TTF_LIBRARIES}
    pthread
    m
)

# -----------------------------------------------------------------------------
# Running
#
# The guest images and the game data are read from paths relative to the cwd;
# run from the project root (main.c chdirs into game/ before entering):
#   ./build/thotd_recomp                      # defaults: game/thotd_nocd.exe + work/gamebios.dll
#   ./build/thotd_recomp game/thotd_nocd.exe work/gamebios.dll
# -----------------------------------------------------------------------------