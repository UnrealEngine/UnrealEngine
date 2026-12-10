// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ -fautortfm -mllvm -autortfm-error-on-unsupported -fextend-variable-liveness -fno-exceptions %linux_x64_options     -S -emit-llvm -O0 -o - %s | FileCheck %s %filecheck_options --implicit-check-not=autortfm_llvm_fail
// RUN: clang++ -fautortfm -mllvm -autortfm-error-on-unsupported -fextend-variable-liveness -fno-exceptions %linux_aarch64_options -S -emit-llvm -O0 -o - %s | FileCheck %s %filecheck_options --implicit-check-not=autortfm_llvm_fail
// RUN: clang++ -fautortfm -mllvm -autortfm-error-on-unsupported -fextend-variable-liveness -fno-exceptions %linux_x64_options     -S -emit-llvm -O1 -o - %s | FileCheck %s %filecheck_options --implicit-check-not=autortfm_llvm_fail
// RUN: clang++ -fautortfm -mllvm -autortfm-error-on-unsupported -fextend-variable-liveness -fno-exceptions %linux_aarch64_options -S -emit-llvm -O1 -o - %s | FileCheck %s %filecheck_options --implicit-check-not=autortfm_llvm_fail
// RUN: clang++ -fautortfm -mllvm -autortfm-error-on-unsupported -fextend-variable-liveness -fno-exceptions %linux_x64_options     -S -emit-llvm -O2 -o - %s | FileCheck %s %filecheck_options --implicit-check-not=autortfm_llvm_fail
// RUN: clang++ -fautortfm -mllvm -autortfm-error-on-unsupported -fextend-variable-liveness -fno-exceptions %linux_aarch64_options -S -emit-llvm -O2 -o - %s | FileCheck %s %filecheck_options --implicit-check-not=autortfm_llvm_fail
// RUN: clang++ -fautortfm -mllvm -autortfm-error-on-unsupported -fextend-variable-liveness -fno-exceptions %linux_x64_options     -S -emit-llvm -O3 -o - %s | FileCheck %s %filecheck_options --implicit-check-not=autortfm_llvm_fail
// RUN: clang++ -fautortfm -mllvm -autortfm-error-on-unsupported -fextend-variable-liveness -fno-exceptions %linux_aarch64_options -S -emit-llvm -O3 -o - %s | FileCheck %s %filecheck_options --implicit-check-not=autortfm_llvm_fail

// Tests that closed code compiles cleanly when built with
// -fextend-variable-liveness. That flag makes Clang emit an llvm.fake.use
// intrinsic for each user variable at the end of its scope, and those
// intrinsics must be treated as benign by the instrumentation rather than
// reported as unsupported. The intrinsics are left in place in the closed
// clone so that the debugging benefit the flag exists for survives the clone,
// and the real writes around them are still recorded.

#include "AutoRTFM.h"

// CHECK-LABEL: define dso_local {{.*}}i32 @__RTFM.WriteThroughPointer(
// CHECK:       call void @autortfm_record_write_4(
// CHECK:       call void (...) @llvm.fake.use(
extern "C" int WriteThroughPointer(int* Pointer, int Value)
{
	int Incremented = Value + 1;
	*Pointer = Incremented;
	return Incremented;
}
