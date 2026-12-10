// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Tests that the EarlyPass catches enable→disable violations before
// optimisation. The error is produced at the direct call site regardless
// of optimisation level.

// RUN: not clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O0 -o - %s 2>&1 | FileCheck %s %filecheck_options
// RUN: not clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O1 -o - %s 2>&1 | FileCheck %s %filecheck_options
// RUN: not clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O2 -o - %s 2>&1 | FileCheck %s %filecheck_options
// RUN: not clang++ -fautortfm -fno-exceptions %linux_aarch64_options -S -emit-llvm -O0 -o - %s 2>&1 | FileCheck %s %filecheck_options
// RUN: not clang++ -fautortfm -fno-exceptions %linux_aarch64_options -S -emit-llvm -O1 -o - %s 2>&1 | FileCheck %s %filecheck_options
// RUN: not clang++ -fautortfm -fno-exceptions %linux_aarch64_options -S -emit-llvm -O2 -o - %s 2>&1 | FileCheck %s %filecheck_options

#include "AutoRTFM.h"

extern "C" void AnExternalFunction();

extern "C" AUTORTFM_DISABLE [[clang::noinline]] void DisabledNoinline()
{
	AnExternalFunction();
}

AUTORTFM_DISABLE inline void DisabledInner()
{
	DisabledNoinline();
}

AUTORTFM_DISABLE inline void DisabledOuter()
{
	DisabledInner();
}

// CHECK:      error:{{.*}}call to AutoRTFM-disabled function
extern "C" void EnabledCaller()
{
	DisabledOuter();
}
