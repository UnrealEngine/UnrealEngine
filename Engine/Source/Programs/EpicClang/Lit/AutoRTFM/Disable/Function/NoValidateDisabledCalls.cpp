// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Tests that -autortfm-no-validate-disabled-calls suppresses the
// "call to AutoRTFM-disabled function" compile-time error.

// Verify the error IS produced without the flag:
// RUN: not clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O0 -o /dev/null %s 2>&1 | FileCheck --check-prefix=ERROR %s %filecheck_options

// Verify the error is NOT produced with the flag (output IR to stdout so FileCheck has input):
// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -mllvm -autortfm-no-validate-disabled-calls -S -emit-llvm -O0 -o - %s 2>&1 | FileCheck --check-prefix=SUPPRESSED %s %filecheck_options

#include "AutoRTFM.h"

extern "C" void AnExternalFunction();

extern "C" AUTORTFM_DISABLE [[clang::noinline]] void Disabled()
{
	AnExternalFunction();
}

// ERROR: error:{{.*}}call to AutoRTFM-disabled function
// SUPPRESSED-NOT: call to AutoRTFM-disabled function
// SUPPRESSED: @Enabled
extern "C" void Enabled()
{
	Disabled();
}
