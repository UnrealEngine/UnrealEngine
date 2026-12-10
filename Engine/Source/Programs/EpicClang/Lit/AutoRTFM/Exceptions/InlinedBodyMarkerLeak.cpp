// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Tests that body markers for inlined functions are properly balanced on
// exception paths. When an open function that unconditionally throws is
// inlined into a closed clone, the body marker's begin_mode(open) must
// have a corresponding end_mode on the unwind path. Without this, the
// mode stack has a stale entry that blocks outer markers from being
// popped correctly.

// RUN: clang-cl %windows_options /EHsc -fautortfm /c -Xclang -emit-llvm /O1 /Fo%t_win.ll %s
// RUN: FileCheck %s %filecheck_options --input-file=%t_win.ll --check-prefixes=CHECK,WIN

// RUN: clang++ -fautortfm %linux_x64_options -S -emit-llvm -O1 -o - %s | FileCheck %s %filecheck_options --check-prefixes=CHECK,LINUX

#include "AutoRTFM.h"

extern "C" void AnExternalFunction();

// Open + no-sanitize function that unconditionally throws. Its body marker
// is begin_mode(open). When inlined, the throw becomes an invoke whose
// unwind path must pop the body marker.
[[clang::autortfm(autortfm_mode_open), clang::autortfm_no_sanitize, clang::noinline]]
void OpenNoSanitizeThenThrow()
{
	throw 42;
}

// Caller with try/catch. The closed clone inlines OpenNoSanitizeThenThrow.
// The exception path must pop the call-site marker (open mode) before
// reaching the catch handler.
//
// CHECK-LABEL: define {{.*}} @__RTFM.{{.*}}Caller
// CHECK:       invoke {{.*}}OpenNoSanitizeThenThrow
//
// Normal path has maybe_throw:
// CHECK:       call void @autortfm_maybe_throw()
//
// Exception path also has maybe_throw:
// WIN:         cleanuppad
// WIN:         call void @autortfm_maybe_throw()
// LINUX:       landingpad
// LINUX:       call void @autortfm_maybe_throw()

extern "C" void Caller()
{
	try
	{
		OpenNoSanitizeThenThrow();
	}
	catch (...) {}
}
