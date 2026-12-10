// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang-cl %windows_options -fepictsan -fautortfm /c -Xclang -emit-llvm /Od /Fo%t_Od.ll %s && FileCheck %s %filecheck_options --input-file=%t_Od.ll --implicit-check-not=autortfm_atomic_hazard
// RUN: clang-cl %windows_options -fepictsan -fautortfm /c -Xclang -emit-llvm /O2 /Fo%t_O2.ll %s && FileCheck %s %filecheck_options --input-file=%t_O2.ll --implicit-check-not=autortfm_atomic_hazard

// Under EpicTSAN the release barrier after a static local initializer is a
// compare-exchange on the guard variable tagged as instrumentation. A closed
// variant keeps it, lowered to the EpicTSAN compare-exchange call, and does not
// report it as an atomic hazard.

#include "AutoRTFM.h"

extern "C" int Compute();

// CHECK-LABEL: define {{.*}}@__RTFM.UseStatic(
// CHECK: @__Instrument_AtomicCompareExchange_int32(ptr @"?$TSS0@?1??UseStatic@@9@4HA"
// CHECK: ret i32
extern "C" int UseStatic()
{
	static int Value = Compute();
	return Value;
}
