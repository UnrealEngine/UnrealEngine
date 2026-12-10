// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ -fautortfm -fno-exceptions -fsanitize=autortfm %linux_x64_options -S -emit-llvm -O1 -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions -fsanitize=autortfm %linux_aarch64_options -S -emit-llvm -O1 -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions -fsanitize=autortfm %linux_x64_options -S -emit-llvm -O2 -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions -fsanitize=autortfm %linux_aarch64_options -S -emit-llvm -O2 -o - %s | FileCheck %s %filecheck_options

#include "AutoRTFM.h"

extern "C" void AnExternalFunction();

// The trampoline runs Function(), called or inlined, unrecorded, then
// maybe_throw(). Sanitizer control is in the Function() body, not the trampoline.
// CHECK-LABEL: void @__RTFM._Z8FunctionRc(
// CHECK-NOT:   autortfm_record_write
// CHECK:       {{call void @(_Z8FunctionRc|AnExternalFunction)}}
// CHECK-NOT:   autortfm_record_write
// CHECK:       call void @autortfm_maybe_throw()
// CHECK-NEXT:  ret
AUTORTFM_OPEN_NO_VALIDATION void Function(char& X)
{
	X = 42;
	AnExternalFunction();
}

// Verify the caller's closed clone: disable/enable sanitizer around the
// inlined open_no_sanitize body, maybe_throw() on return.
// CHECK-LABEL: void @__RTFM.CallFunction(
// CHECK-NOT:   autortfm_record_write
// CHECK:       [[HANDLE:%[0-9a-zA-Z_.]+]] = {{(tail )?}}call ptr @autortfm_disable_sanitizer()
// CHECK:       call void @AnExternalFunction
// CHECK:       call void @autortfm_enable_sanitizer(ptr [[HANDLE]])
// CHECK:       call void @autortfm_maybe_throw()
// CHECK:       ret
extern "C" void CallFunction(char& X)
{
	Function(X);
}
