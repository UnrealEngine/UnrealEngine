// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O0 -o - %s 2>&1 | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -S -emit-llvm -O0 -o - %s 2>&1 | FileCheck %s %filecheck_options

// An infer function that guards a disabled call with UnreachableIfTransactional()
// should infer to enable. UnreachableIfTransactional() uses
// autortfm_is_context_status() (via IsTransactional()), not autortfm_is_closed()
// (via IsClosed()), but both are valid closed-context guards.

// CHECK-NOT: autortfm_mode_disable{{.*}}InferWithGuard

// Verify the function infers to enable and gets a closed clone.
// CHECK: void @__RTFM.InferWithGuard()

#include "AutoRTFM.h"

extern "C" AUTORTFM_DISABLE void DisabledFunction();

extern "C" AUTORTFM_INFER void InferWithGuard()
{
	AutoRTFM::UnreachableIfTransactional();
	DisabledFunction();
}

// Calling InferWithGuard from an enable function should not error,
// because InferWithGuard should have inferred to enable.
extern "C" void Caller()
{
	InferWithGuard();
}
