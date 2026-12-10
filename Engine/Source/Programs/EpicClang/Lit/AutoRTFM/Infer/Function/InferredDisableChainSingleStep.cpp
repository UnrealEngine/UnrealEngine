// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: not clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O0 -o /dev/null %s 2>&1 | FileCheck %s %filecheck_options

// Regression test: when an enabled function calls a single inferred-to-disable
// function, the diagnostic should show that the callee was inferred and name
// the explicitly disabled function it calls.

#include "AutoRTFM.h"

extern "C" AUTORTFM_DISABLE void ExplicitlyDisabled();

extern "C" AUTORTFM_INFER void InferredFunc()
{
	ExplicitlyDisabled();
}

// CHECK:      error:{{.*}}call to AutoRTFM-disabled function 'InferredFunc' from AutoRTFM-enabled function 'Caller'
// CHECK:      note:{{.*}}via AutoRTFM-inferred function 'InferredFunc'
// CHECK:      note:{{.*}}declaration of AutoRTFM-disabled function 'ExplicitlyDisabled' here
extern "C" void Caller()
{
	InferredFunc();
}
