/* For zig cc (x86-windows-gnu) with _MSC_VER defined: the MSVC intrinsics the host uses that clang
 * lacks. Found first on the include path, so clang's own intrin.h (which breaks with _MSC_VER) is
 * never read. __readfsdword and __writefsdword are clang builtins. */
#ifndef THOTD_ZIG_INTRIN_H
#define THOTD_ZIG_INTRIN_H
#include <cpuid.h>
#include <stdint.h>
static inline uint64_t __rdtsc(void) { return __builtin_ia32_rdtsc(); }
static inline void __cpuidex(int info[4], int leaf, int sub) {
    __cpuid_count(leaf, sub, info[0], info[1], info[2], info[3]);
}
#endif
