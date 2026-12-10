// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O0 -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -S -emit-llvm -O0 -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O1 -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -S -emit-llvm -O1 -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O2 -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -S -emit-llvm -O2 -o - %s | FileCheck %s %filecheck_options
// RUN: clang-cl %windows_options -fautortfm /c -Xclang -emit-llvm /Od /Fo%t_winOd.ll %s && FileCheck %s %filecheck_options --input-file=%t_winOd.ll
// RUN: clang-cl %windows_options -fautortfm /c -Xclang -emit-llvm /O1 /Fo%t_winO1.ll %s && FileCheck %s %filecheck_options --input-file=%t_winO1.ll
// RUN: clang-cl %windows_options -fautortfm /c -Xclang -emit-llvm /O2 /Fo%t_winO2.ll %s && FileCheck %s %filecheck_options --input-file=%t_winO2.ll

#include "AutoRTFM.h"

extern "C" void AnExternalFunction();

// AlwaysInline() is always_inline + inline, so its body is inlined and the function definition is DCE'd.
// Internal functions have no trampoline.
// CHECK-NOT: define dso_local void @__RTFM.AlwaysInline
extern "C" [[clang::autortfm(autortfm_mode_internal), clang::always_inline]] inline void AlwaysInline()
{
	AnExternalFunction();
}

// AlwaysInline() is inlined into both open and closed callers.
// Internal mode means no instrumentation — just the direct call.
// CHECK-LABEL: void @CallAlwaysInline()
// CHECK-NOT:   autortfm
// CHECK:       call void @AnExternalFunction()
// CHECK:       ret void

// CHECK-LABEL: void @__RTFM.CallAlwaysInline()
// CHECK-NOT:   autortfm
// CHECK:       call void @AnExternalFunction()
// CHECK:       ret void
extern "C" void CallAlwaysInline()
{
	AlwaysInline();
}
