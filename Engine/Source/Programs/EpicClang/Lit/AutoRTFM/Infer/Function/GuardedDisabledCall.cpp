// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O0 -o - %s 2>&1 | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -S -emit-llvm -O0 -o - %s 2>&1 | FileCheck %s %filecheck_options

// An infer function that calls a disabled function only when not closed
// (guarded by !autortfm_is_closed()) should infer to enable, not disable.
// The disabled call is unreachable from closed context, so the function
// is safe to call from enabled code.

// The function should infer to enable (not disable), so no mode attribute
// is printed and no validation error is produced.
// CHECK-NOT: autortfm_mode_disable{{.*}}InferWithGuard

// Verify the function exists and has a closed clone (enable functions get cloned).
// CHECK: void @__RTFM.InferWithGuard()

#include "AutoRTFM.h"

extern "C" AUTORTFM_DISABLE void DisabledFunction();

extern "C" AUTORTFM_INFER void InferWithGuard()
{
	if (!autortfm_is_closed())
	{
		DisabledFunction();
	}
}

// Calling InferWithGuard from an enable function should not error,
// because InferWithGuard should have inferred to enable.
extern "C" void Caller()
{
	InferWithGuard();
}
