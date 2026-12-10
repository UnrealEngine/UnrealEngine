// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O0 -o - %s 2>&1 | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -S -emit-llvm -O0 -o - %s 2>&1 | FileCheck %s %filecheck_options

// An infer function that calls a disabled function only when not closed,
// using an explicit comparison (== false) instead of logical not (!).
//
// The disabled call is unreachable from closed context, so the function
// should infer to enable, not disable.

// CHECK: void @__RTFM.GuardedWithICmp()

#include "AutoRTFM.h"

extern "C" AUTORTFM_DISABLE void DisabledFunction();

extern "C" AUTORTFM_INFER void GuardedWithICmp()
{
	if (autortfm_is_closed() == false)
	{
		DisabledFunction();
	}
}

// Calling from an enable function should not error.
extern "C" void Caller()
{
	GuardedWithICmp();
}
