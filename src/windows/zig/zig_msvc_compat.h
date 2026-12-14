/*
 * zig_msvc_compat.h - for building the Windows host with zig cc (x86-windows-gnu), not MSVC.
 *
 * Use: zig cc -target x86-windows-gnu -include src/windows/zig/zig_msvc_compat.h -D_MSC_VER=1944 -D_M_IX86=600 ...
 *
 * Why: pcrecomp's native32.c refuses to build unless _MSC_VER and _M_IX86 are defined (its MSVC
 * inline-asm guard), and the Windows headers then take mingw's named-union mode: DUMMYUNIONNAME is
 * `u`, so members of the anonymous unions in DDSURFACEDESC, DDPIXELFORMAT and IMAGE_IMPORT_DESCRIPTOR
 * are not reachable as `d.lPitch`, as MSVC code writes them. Defining the DUMMYUNIONNAME and
 * DUMMYSTRUCTNAME macros as empty, before any header, keeps the anonymous form. Nothing else changes.
 *
 * Included first (-include), so it runs before the first Windows header. MSVC never reads this file.
 */
#ifndef THOTD_ZIG_MSVC_COMPAT_H
#define THOTD_ZIG_MSVC_COMPAT_H

#define DUMMYUNIONNAME
#define DUMMYUNIONNAME1
#define DUMMYUNIONNAME2
#define DUMMYUNIONNAME3
#define DUMMYUNIONNAME4
#define DUMMYUNIONNAME5
#define DUMMYUNIONNAME6
#define DUMMYUNIONNAME7
#define DUMMYUNIONNAME8
#define DUMMYUNIONNAME9
#define DUMMYSTRUCTNAME
#define DUMMYSTRUCTNAME2
#define DUMMYSTRUCTNAME3
#define DUMMYSTRUCTNAME4
#define DUMMYSTRUCTNAME5

#endif
