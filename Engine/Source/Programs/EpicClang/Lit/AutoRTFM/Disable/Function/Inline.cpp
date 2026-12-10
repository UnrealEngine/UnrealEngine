// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Calling an AUTORTFM_DISABLE inline function from a transactional context is a compile error.
// Validated at all optimisation levels — the EarlyPass (ValidateDisabledCalls) catches the
// violation before optimisation, so the error is consistent regardless of inlining decisions.
// RUN: not clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O0 -o /dev/null %s 2>&1 | FileCheck %s %filecheck_options
// RUN: not clang++ -fautortfm -fno-exceptions %linux_aarch64_options -S -emit-llvm -O0 -o /dev/null %s 2>&1 | FileCheck %s %filecheck_options
// RUN: not clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O1 -o /dev/null %s 2>&1 | FileCheck %s %filecheck_options
// RUN: not clang++ -fautortfm -fno-exceptions %linux_aarch64_options -S -emit-llvm -O1 -o /dev/null %s 2>&1 | FileCheck %s %filecheck_options
// RUN: not clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O2 -o /dev/null %s 2>&1 | FileCheck %s %filecheck_options
// RUN: not clang++ -fautortfm -fno-exceptions %linux_aarch64_options -S -emit-llvm -O2 -o /dev/null %s 2>&1 | FileCheck %s %filecheck_options
// RUN: not clang-cl %windows_options -fautortfm /c -Xclang -emit-llvm /Od /Fo%t_winOd.ll %s 2>&1 | FileCheck %s %filecheck_options
// RUN: not clang-cl %windows_options -fautortfm /c -Xclang -emit-llvm /O1 /Fo%t_winO1.ll %s 2>&1 | FileCheck %s %filecheck_options
// RUN: not clang-cl %windows_options -fautortfm /c -Xclang -emit-llvm /O2 /Fo%t_winO2.ll %s 2>&1 | FileCheck %s %filecheck_options

#include "AutoRTFM.h"

extern "C" void AnExternalFunction();

extern "C" AUTORTFM_DISABLE inline void Inline()
{
	AnExternalFunction();
}

// CHECK:      error:{{.*}}call to AutoRTFM-disabled function
extern "C" void CallInline()
{
	Inline();
}
