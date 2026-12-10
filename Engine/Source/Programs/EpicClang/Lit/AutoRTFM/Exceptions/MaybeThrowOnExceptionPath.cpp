// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Tests that the closed clone emits autortfm_maybe_throw() on both the
// normal return path AND the exception unwind path when calling an open
// function that may throw. Without the unwind-path maybe_throw(), a
// transaction abort check is silently skipped when the open function
// throws a C++ exception.

// RUN: clang-cl %windows_options /EHsc -fautortfm /c -Xclang -emit-llvm /O1 /Fo%t_win.ll %s
// RUN: FileCheck %s %filecheck_options --input-file=%t_win.ll --check-prefixes=CHECK,WIN

// RUN: clang++ -fautortfm %linux_x64_options -S -emit-llvm -O1 -o - %s | FileCheck %s %filecheck_options --check-prefixes=CHECK,LINUX

#include "AutoRTFM.h"

void AnExternalFunction();

// Open function that may throw (C++ linkage, not noexcept).
AUTORTFM_OPEN [[clang::noinline]] void OpenMayThrow()
{
	AnExternalFunction();
}

// The closed clone must have maybe_throw() on both the normal path
// and the exception cleanup path.
//
// CHECK-LABEL:  define {{.*}} @__RTFM.{{.*}}Caller
// CHECK:          invoke {{.*}}OpenMayThrow
//
// Normal path has maybe_throw:
// CHECK:          call void @autortfm_maybe_throw()
//
// WinEH: cleanuppad with maybe_throw on the exception path.
// WIN:            cleanuppad within none []
// WIN-NEXT:       call void @autortfm_maybe_throw()
// WIN:            cleanupret
//
// Itanium: landingpad with maybe_throw on the exception path.
// LINUX:          landingpad
// LINUX:          call void @autortfm_maybe_throw()

extern "C" void Caller()
{
	try
	{
		OpenMayThrow();
	}
	catch (...) {}
}
