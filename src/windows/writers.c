/*
 * writers.c (windows) - the renderer writers' entry points on Windows (src/common/capcore.c).
 *
 * MSVC's linker has no --wrap. Instead, every generated file that calls a writer but does not
 * define it is compiled with -Dsub_X=nx_sub_X (CMakeLists.txt), so its calls (recomp_0024.c, and
 * the dispatch table's entries) come here, and these call the original by its own name. The file
 * that defines the writers is compiled without the renames. That is the same set of calls --wrap
 * reaches on Linux: a call inside the defining file is not wrapped by either.
 */
#include "capcore.h"

void sub_0058830D(void);
void sub_005894EC(void);
void sub_00589E40(void);
void sub_0058AB88(void);
void sub_0058B5AC(void);

void nx_sub_0058830D(void) { cap_writer(0, sub_0058830D); }
void nx_sub_005894EC(void) { cap_writer(1, sub_005894EC); }
void nx_sub_00589E40(void) { cap_writer(2, sub_00589E40); }
void nx_sub_0058AB88(void) { cap_writer(3, sub_0058AB88); }
void nx_sub_0058B5AC(void) { cap_writer(4, sub_0058B5AC); }
