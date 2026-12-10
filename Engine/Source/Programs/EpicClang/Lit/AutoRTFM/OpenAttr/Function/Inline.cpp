// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O1 -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -S -emit-llvm -O1 -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O2 -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -S -emit-llvm -O2 -o - %s | FileCheck %s %filecheck_options
// RUN: clang-cl %windows_options -fautortfm /c -Xclang -emit-llvm /O1 /Fo%t_winO1.ll %s && FileCheck %s %filecheck_options --input-file=%t_winO1.ll
// RUN: clang-cl %windows_options -fautortfm /c -Xclang -emit-llvm /O2 /Fo%t_winO2.ll %s && FileCheck %s %filecheck_options --input-file=%t_winO2.ll

#include "AutoRTFM.h"

extern "C" void AnExternalFunction();

// Inline() has C++ inline linkage, so it is inlined into CallInline() and
// DCE'd before InstrumentationPass runs. Verify the closed clone of the
// caller: the inlined open body is NOT instrumented, and maybe_throw()
// handles the open->closed transition on return.

// CHECK-LABEL: void @__RTFM.CallInline()
// CHECK-NOT:   autortfm_record_write
// CHECK:       call void @AnExternalFunction
// CHECK:       call void @autortfm_maybe_throw()
// CHECK:       ret void
extern "C" AUTORTFM_OPEN inline void Inline()
{
	AnExternalFunction();
}

extern "C" void CallInline()
{
	Inline();
}
