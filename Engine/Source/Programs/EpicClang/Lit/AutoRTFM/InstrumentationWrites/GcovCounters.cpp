// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ -fautortfm -fno-exceptions -fprofile-arcs %linux_x64_options -S -emit-llvm -O2 -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions -fprofile-arcs -fprofile-update=atomic %linux_x64_options -S -emit-llvm -O2 -o - %s | FileCheck --check-prefix=ATOMIC %s %filecheck_options --implicit-check-not=autortfm_atomic_hazard

// A closed variant updates the arc counters of -fprofile-arcs in place. No
// counter store is recorded for rollback and no atomic counter update is an
// atomic hazard, while the function's other global writes are still recorded.

#include "AutoRTFM.h"

extern "C" void SomeFunctionDeclaration();

int Global;

// CHECK-LABEL: define {{.*}}@__RTFM.WriteGlobal(
// CHECK-NOT: autortfm_record_write_8
// CHECK: store i64 {{.*}}@__llvm_gcov_ctr
// CHECK-NOT: autortfm_record_write_8
// CHECK: @autortfm_record_write_4(ptr {{.*}}Global
// CHECK-NOT: autortfm_record_write_8
// CHECK: ret void

// ATOMIC-LABEL: define {{.*}}@__RTFM.WriteGlobal(
// ATOMIC: atomicrmw add ptr {{.*}}@__llvm_gcov_ctr{{.*}}, i64 1 monotonic
// ATOMIC: @autortfm_record_write_4(ptr {{.*}}Global
// ATOMIC: ret void
extern "C" void WriteGlobal()
{
	Global = 42;
}

// CHECK-LABEL: define {{.*}}@__RTFM.WriteGlobalIf(
// CHECK-NOT: autortfm_record_write_8
// CHECK: store i64 {{.*}}, ptr getelementptr inbounds {{.*}}@__llvm_gcov_ctr
// CHECK-NOT: autortfm_record_write_8
// CHECK: @autortfm_record_write_4(ptr {{.*}}Global
// CHECK-NOT: autortfm_record_write_8
// CHECK: ret void

// ATOMIC-LABEL: define {{.*}}@__RTFM.WriteGlobalIf(
// ATOMIC: atomicrmw add ptr getelementptr inbounds {{.*}}@__llvm_gcov_ctr{{.*}}, i64 1 monotonic
// ATOMIC: @autortfm_record_write_4(ptr {{.*}}Global
// ATOMIC: ret void
extern "C" void WriteGlobalIf(bool C)
{
	if (C)
	{
		Global = 13;
		SomeFunctionDeclaration();
	}
}
