// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -O2 -S -emit-llvm -o %t_lin64.ll %s
// RUN: FileCheck %s %filecheck_options --input-file=%t_lin64.ll --check-prefix=CALLER
// RUN: FileCheck %s %filecheck_options --input-file=%t_lin64.ll --check-prefix=NOCLONE
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -O2 -S -emit-llvm -o %t_linaarch.ll %s
// RUN: FileCheck %s %filecheck_options --input-file=%t_linaarch.ll --check-prefix=CALLER
// RUN: FileCheck %s %filecheck_options --input-file=%t_linaarch.ll --check-prefix=NOCLONE
// RUN: clang-cl %windows_options -fautortfm /clang:-O2 /c -Xclang -emit-llvm /Fo%t_win.bc %s
// RUN: FileCheck %s %filecheck_options --input-file=%t_win.bc --check-prefix=CALLER
// RUN: FileCheck %s %filecheck_options --input-file=%t_win.bc --check-prefix=NOCLONE

// The companion to IsClosedGuardInlinedFromOpenMode.cpp. Here the guard is
// written in the enable-mode function itself rather than arriving by inlining, so
// it really is a closed-context guard. The query folds to true in the closed
// clone, the guarded branch is the one taken there, and the code after the guard
// only ever runs in the open. A linkonce_odr callee reached only from that code
// needs no closed variant, and the cloner is expected to leave it alone.

#include "AutoRTFM.h"

// Stands in for AutoRTFM::ForTheRuntime::ReportAutoRTFMHazard, which reports the
// hazard and terminates the process.
extern "C" [[noreturn]] AUTORTFM_OPEN void Report();

// Only ever called from open-only code below, so it needs no closed variant.
// noinline keeps the call site intact so the cloning decision is observable.
extern "C" inline void __attribute__((noinline)) OpenOnlyCallee(bool* Flag)
{
	*Flag = true;
}

extern "C" void Guarded(bool* Flag)
{
	if (autortfm_is_closed())
	{
		Report();
	}

	OpenOnlyCallee(Flag);
}

// The guarded function itself is still cloned.
// CALLER: define{{[^@]+}}@__RTFM.Guarded(

// The open-only callee is not.
// NOCLONE-NOT: @__RTFM.OpenOnlyCallee
