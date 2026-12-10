// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Tests that call-site markers for open/internal functions are properly
// balanced when the callee contains potentially-throwing code. The
// call-to-invoke promotion ensures end_mode runs on the exception path.

// RUN: clang-cl %windows_options /EHsc -fautortfm /c -Xclang -emit-llvm /O1 /Fo%t_win.ll %s
// RUN: FileCheck %s %filecheck_options --input-file=%t_win.ll --check-prefixes=CHECK,WIN

// RUN: clang++ -fautortfm %linux_x64_options -S -emit-llvm -O1 -o - %s | FileCheck %s %filecheck_options --check-prefixes=CHECK,LINUX

#include "AutoRTFM.h"

void MayThrow();

[[clang::autortfm(autortfm_mode_internal), clang::noinline]]
void InternalWrapper()
{
	MayThrow();
}

AUTORTFM_OPEN [[clang::noinline]] void OpenCaller()
{
	InternalWrapper();
}

// The closed clone must compile without mode stack errors and have
// maybe_throw on both normal and exception paths.
//
// CHECK-LABEL: define {{.*}} @__RTFM.{{.*}}Caller
// CHECK:       {{call|invoke}} {{.*}}OpenCaller
// CHECK:       call void @autortfm_maybe_throw()
//
// WIN:         cleanuppad
// WIN:         call void @autortfm_maybe_throw()
// LINUX:       landingpad
// LINUX:       call void @autortfm_maybe_throw()

extern "C" void Caller()
{
	try
	{
		OpenCaller();
	}
	catch (...) {}
}
