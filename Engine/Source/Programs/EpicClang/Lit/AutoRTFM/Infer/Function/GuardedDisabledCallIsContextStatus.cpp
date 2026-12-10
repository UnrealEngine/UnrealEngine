// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O0 -o - %s 2>&1 | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -S -emit-llvm -O0 -o - %s 2>&1 | FileCheck %s %filecheck_options

// An infer function that calls a disabled function only when not transactional
// (guarded by !autortfm_is_context_status(on_track)) should infer to enable.
// autortfm_is_context_status(on_track) is constant-folded to true in the closed
// clone, making the disabled call dead code.

// CHECK-NOT: autortfm_mode_disable{{.*}}InferWithGuard

// Verify the function infers to enable and gets a closed clone.
// CHECK: void @__RTFM.InferWithGuard()

#include "AutoRTFM.h"

extern "C" AUTORTFM_DISABLE void DisabledFunction();

extern "C" AUTORTFM_INFER void InferWithGuard()
{
	if (!autortfm_is_context_status(autortfm_status_on_track))
	{
		DisabledFunction();
	}
}

// Calling InferWithGuard from an enable function should not error.
extern "C" void Caller()
{
	InferWithGuard();
}
