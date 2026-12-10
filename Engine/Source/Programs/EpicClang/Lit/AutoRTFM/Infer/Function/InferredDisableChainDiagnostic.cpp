// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: not clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O0 -o /dev/null %s 2>&1 | FileCheck %s %filecheck_options

// When an enabled function calls an inferred-to-disable function, the error
// should show the full inference chain from the immediate inferred callee
// down to the root explicitly-disabled function.

#include "AutoRTFM.h"

extern "C" AUTORTFM_DISABLE void ExplicitlyDisabled();

extern "C" AUTORTFM_INFER void InferInner()
{
	ExplicitlyDisabled();
}

extern "C" AUTORTFM_INFER void InferOuter()
{
	InferInner();
}

// CHECK:      error:{{.*}}call to AutoRTFM-disabled function 'InferOuter' from AutoRTFM-enabled function 'Caller'
// CHECK:      note:{{.*}}via AutoRTFM-inferred function 'InferOuter'
// CHECK:      note:{{.*}}via AutoRTFM-inferred function 'InferInner'
// CHECK:      note:{{.*}}declaration of AutoRTFM-disabled function 'ExplicitlyDisabled' here
extern "C" void Caller()
{
	InferOuter();
}
