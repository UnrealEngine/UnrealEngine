// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// The same source is compiled twice. With -DOPEN_ONLY_TU, Shared is only called
// from open code, so GatherNonTransactionalFunctions transitively excludes it
// from cloning and this TU's copy of the linkonce_odr symbol carries neither a
// __RTFM. clone nor a magic prefix. Without the define, Shared is reached
// indirectly from closed code, so this TU's copy is cloned and prefixed.
//
// RUN: clang-cl %windows_options -fautortfm /O2 /c -Xclang -emit-llvm /DOPEN_ONLY_TU /Fo%t_open.ll %s
// RUN: FileCheck %s %filecheck_options --check-prefix=OPEN --input-file=%t_open.ll
// RUN: clang-cl %windows_options -fautortfm /O2 /c -Xclang -emit-llvm /Fo%t_closed.ll %s
// RUN: FileCheck %s %filecheck_options --check-prefix=CLOSED --input-file=%t_closed.ll
//
// OPEN: define linkonce_odr {{.*}} @"[[SHARED:[?]Shared@@[^"]*]]"(
// OPEN-NOT: prefix i64
// OPEN-NOT: define {{.*}} @"__RTFM.[[SHARED]]"(
//
// The clone's COMDAT is specifically its own generated-name group, rather
// than merely some arbitrary COMDAT inherited from the source.
// CLOSED: $"__RTFM.[[SHARED:[?]Shared@@[^"]*]]" = comdat any
// CLOSED: define linkonce_odr {{.*}} @"[[SHARED]]"({{.*}}prefix i64 add (i64 ptrtoint (ptr @"__RTFM.[[SHARED]]" to i64)
// CLOSED: define linkonce_odr hidden {{.*}} @"__RTFM.[[SHARED]]"({{.*}}){{.*}} comdat {

// Both copies compete under IMAGE_COMDAT_SELECT_ANY. lld's default is first
// wins, which would let the excluded (prefix-less) copy prevail and leave the
// closed caller's autortfm_lookup_function(&Shared) unable to find
// __RTFM.Shared at runtime. The AutoRTFM lld patch prefers a COMDAT copy with
// non-zero prefix data, so the prefixed copy must win in either link order.
// The map file lists the prevailing object for each symbol.
//
// RUN: clang-cl %windows_options -fautortfm /O2 /c /DOPEN_ONLY_TU /Fo%t_open.obj %s
// RUN: clang-cl %windows_options -fautortfm /O2 /c /Fo%t_closed.obj %s
// RUN: lld-link /nodefaultlib /noentry /dll /force:unresolved /map:%t_oc.map /out:%t_oc.dll %t_open.obj %t_closed.obj
// RUN: FileCheck %s %filecheck_options --check-prefix=MAP --input-file=%t_oc.map
// RUN: lld-link /nodefaultlib /noentry /dll /force:unresolved /map:%t_co.map /out:%t_co.dll %t_closed.obj %t_open.obj
// RUN: FileCheck %s %filecheck_options --check-prefix=MAP --input-file=%t_co.map
//
// MAP: ?Shared@@YAHH@Z {{.*}}_closed.obj
// MAP: __RTFM.?Shared@@YAHH@Z {{.*}}_closed.obj

// Control: with the magic prefix disabled neither copy is prefixed, so lld
// falls back to first wins and link order decides. This proves the MAP checks
// above are exercising the prefix preference rather than link order.
//
// RUN: clang-cl %windows_options -fautortfm -Xclang -mllvm -Xclang -autortfm-no-magic-prefix /O2 /c /Fo%t_closed_np.obj %s
// RUN: lld-link /nodefaultlib /noentry /dll /force:unresolved /map:%t_np.map /out:%t_np.dll %t_open.obj %t_closed_np.obj
// RUN: FileCheck %s %filecheck_options --check-prefix=NOPREFIX --input-file=%t_np.map
//
// NOPREFIX: ?Shared@@YAHH@Z {{.*}}_open.obj

#include "AutoRTFM.h"

// Header-style inline function: linkonce_odr, emitted in every TU that uses
// it. noinline keeps it out of line so the symbol exists to compete for.
__declspec(noinline) inline int Shared(int X) { return X * 3; }

#if defined(OPEN_ONLY_TU)
extern "C" int OpenCaller(int X)
{
	int Result = 0;
	AutoRTFM::Open([&] { Result = Shared(X); });
	return Result;
}
#else
extern "C" int (*volatile GShared)(int) = &Shared;
extern "C" int ClosedCaller(int X)
{
	int Result = 0;
	AutoRTFM::Transact([&] { Result = GShared(X); });
	return Result;
}
#endif
