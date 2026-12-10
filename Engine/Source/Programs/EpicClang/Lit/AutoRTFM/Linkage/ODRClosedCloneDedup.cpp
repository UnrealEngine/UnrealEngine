// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ --driver-mode=g++ -fautortfm -fno-exceptions %linux_x64_options -fPIC -O2 -c -o %t_linux_a.o %s
// RUN: clang++ --driver-mode=g++ -fautortfm -fno-exceptions %linux_x64_options -fPIC -O2 -DSECOND_TU -c -o %t_linux_b.o %s
// RUN: clang++ %linux_x64_options -shared -fuse-ld=lld -nostdlib -o %t_linux.so %t_linux_a.o %t_linux_b.o
// RUN: llvm-nm --defined-only %t_linux.so | FileCheck %s %filecheck_options --check-prefix=ELF
// RUN: clang-cl %windows_options -fautortfm /O2 /c /Fo%t_windows_a.obj %s
// RUN: clang-cl %windows_options -fautortfm /O2 /DSECOND_TU /c /Fo%t_windows_b.obj %s
// RUN: lld-link /nodefaultlib /noentry /dll /force:unresolved /opt:noref /map:%t_windows.map /out:%t_windows.dll %t_windows_a.obj %t_windows_b.obj
// RUN: FileCheck %s %filecheck_options --check-prefix=COFF --input-file=%t_windows.map
// RUN: clang++ --driver-mode=g++ -fautortfm -fno-exceptions %linux_x64_options -fPIC -O2 -S -emit-llvm -o %t.ll %s
// RUN: FileCheck %s %filecheck_options --check-prefix=IR --input-file=%t.ll

// Checks that every translation unit emits a coalescable closed clone for an
// ODR function. The linked ELF shared object and the COFF link map retain one
// closed symbol, and the IR retains the prefix and registration references that map
// the prevailing open symbol to it.

#include "AutoRTFM.h"

extern "C" [[clang::noinline]] inline int SharedODR(int Value)
{
	return AutoRTFM::IsClosed() ? Value + 1 : Value;
}

#if defined(SECOND_TU)
extern "C" int UseSharedODRSecond(int Value)
#else
extern "C" int UseSharedODRFirst(int Value)
#endif
{
	int Result = 0;
	AutoRTFM::Transact([&] { Result = SharedODR(Value); });
	return Result;
}

// Globals are emitted before functions, but their relative order is not part
// of the contract. Check the mapping independently of the clone definitions.
// IR-DAG: $__RTFM.SharedODR = comdat any
// IR-DAG: define linkonce_odr{{.*}} @SharedODR({{.*}}prefix i64 add (i64 sub (i64 ptrtoint (ptr @__RTFM.SharedODR to i64)
// IR-DAG: define linkonce_odr hidden{{.*}} @__RTFM.SharedODR({{.*}}comdat
// IR-DAG: @autortfm_open_to_closed_mappings = {{.*}}ptr @SharedODR, ptr @__RTFM.SharedODR

// ELF: {{[0-9a-f]+}} {{[TWtVv]}} __RTFM.SharedODR
// ELF-NOT: {{[0-9a-f]+}} {{[TWtVv]}} __RTFM.SharedODR

// PE images do not generally retain COFF symbols for llvm-nm. The link map
// records retained code and its prevailing input object instead. /opt:noref
// above keeps this otherwise unreferenced ODR pair, so one clone entry proves
// it was coalesced rather than eliminated; the following NOT rejects aliases
// or a second surviving clone.
// COFF: __RTFM.SharedODR {{.*}}ODRClosedCloneDedup.cpp.tmp_windows_a.obj
// COFF-NOT: __RTFM.SharedODR
