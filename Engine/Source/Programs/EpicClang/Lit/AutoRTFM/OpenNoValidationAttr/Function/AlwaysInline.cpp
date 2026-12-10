// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ -fautortfm -fno-exceptions -fsanitize=autortfm %linux_x64_options -S -emit-llvm -O0 -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions -fsanitize=autortfm %linux_aarch64_options -S -emit-llvm -O0 -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions -fsanitize=autortfm %linux_x64_options -S -emit-llvm -O1 -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions -fsanitize=autortfm %linux_aarch64_options -S -emit-llvm -O1 -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions -fsanitize=autortfm %linux_x64_options -S -emit-llvm -O2 -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions -fsanitize=autortfm %linux_aarch64_options -S -emit-llvm -O2 -o - %s | FileCheck %s %filecheck_options
// RUN: clang-cl %windows_options -fautortfm -fsanitize=autortfm /c -Xclang -emit-llvm /Od /Fo%t_winOd.ll %s && FileCheck %s %filecheck_options --input-file=%t_winOd.ll
// RUN: clang-cl %windows_options -fautortfm -fsanitize=autortfm /c -Xclang -emit-llvm /O1 /Fo%t_winO1.ll %s && FileCheck %s %filecheck_options --input-file=%t_winO1.ll
// RUN: clang-cl %windows_options -fautortfm -fsanitize=autortfm /c -Xclang -emit-llvm /O2 /Fo%t_winO2.ll %s && FileCheck %s %filecheck_options --input-file=%t_winO2.ll

#include "AutoRTFM.h"

extern "C" void AnExternalFunction();

// AlwaysInline() has [[clang::always_inline]] and C++ inline linkage, so it is
// inlined into CallAlwaysInline() and DCE'd before InstrumentationPass runs.
// Verify that the closed clone of the caller has the correct behavior:
// disable/enable sanitizer around the inlined open_no_sanitize body, and
// maybe_throw() to handle the open->closed transition on return.

// CHECK-LABEL: void @__RTFM.CallAlwaysInline()
// CHECK-NOT:   autortfm_record_write
// CHECK:       [[HANDLE:%[0-9a-zA-Z_.]+]] = {{(tail )?}}call ptr @autortfm_disable_sanitizer()
// CHECK:       call void @AnExternalFunction
// CHECK:       call void @autortfm_enable_sanitizer(ptr [[HANDLE]])
// CHECK:       call void @autortfm_maybe_throw()
// CHECK:       ret void
extern "C" AUTORTFM_OPEN_NO_VALIDATION [[clang::always_inline]] inline void AlwaysInline()
{
	AnExternalFunction();
}

extern "C" void CallAlwaysInline()
{
	AlwaysInline();
}
