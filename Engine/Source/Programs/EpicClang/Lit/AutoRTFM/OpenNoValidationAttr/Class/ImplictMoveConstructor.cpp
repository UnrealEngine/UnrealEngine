// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ -fautortfm -fno-exceptions -fsanitize=autortfm %linux_x64_options -S -emit-llvm -O3 -o - %s 2>&1 | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions -fsanitize=autortfm %linux_aarch64_options -S -emit-llvm -O3 -o - %s 2>&1 | FileCheck %s %filecheck_options

#include "AutoRTFM.h"

#include <utility>

extern "C" void AnExternalFunction();

// Wrapper has a non-trivial move constructor that calls AnExternalFunction(),
// making the implicit move constructor of Class non-trivial and visible in IR.
struct Wrapper
{
	int V = 0;
	Wrapper() = default;
	Wrapper(Wrapper&& O) : V(O.V) { AnExternalFunction(); }
};

class AUTORTFM_OPEN_NO_VALIDATION Class
{
public:
	Wrapper W;
	// Implicit move constructor calls Wrapper's move constructor.
};

// The implicit move constructor is inlined into Function() and DCE'd at O3.
// Verify the caller's closed clone: disable/enable sanitizer around the
// inlined open_no_sanitize body, maybe_throw() on return.
// CHECK-LABEL: void @__RTFM.Function(
// CHECK-NOT:   autortfm_record_write
// CHECK:       [[HANDLE:%[0-9a-zA-Z_.]+]] = {{(tail )?}}call ptr @autortfm_disable_sanitizer()
// CHECK:       call void @AnExternalFunction
// CHECK:       call void @autortfm_enable_sanitizer(ptr [[HANDLE]])
// CHECK:       call void @autortfm_maybe_throw()
// CHECK:       ret
extern "C" void Function(Class&& O)
{
	Class C{std::move(O)};
}
