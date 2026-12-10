// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Tests that nested AutoRTFMNoSanitize regions correctly suppress redundant
// disable_sanitizer/enable_sanitizer calls. OuterNoSanitize only calls
// InnerNoSanitize (which carries the AutoRTFMNoSanitize attribute), so
// HasSanitizerEnabledCalls returns false and EmitSanitizerCalls elides
// OuterNoSanitize's pair.
// Only InnerNoSanitize (which calls AnExternalFunction, a sanitizer-enabled
// function) keeps its disable/enable pair. After inlining both into Caller,
// a single pair survives.

// RUN: clang++ -fautortfm -fno-exceptions -fsanitize=autortfm %linux_x64_options -S -emit-llvm -O1 -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions -fsanitize=autortfm %linux_aarch64_options -S -emit-llvm -O1 -o - %s | FileCheck %s %filecheck_options

#include "AutoRTFM/Defines.h"

extern "C" void AnExternalFunction();

extern "C" AUTORTFM_OPEN_NO_SANITIZE UE_AUTORTFM_FORCEINLINE inline void InnerNoSanitize()
{
	AnExternalFunction();
}

extern "C" AUTORTFM_OPEN_NO_SANITIZE UE_AUTORTFM_FORCEINLINE inline void OuterNoSanitize()
{
	InnerNoSanitize();
}

// --- Open caller: only one disable/enable pair, no double nesting ---
// CHECK-LABEL: void @Caller(
// CHECK:       [[HANDLE:%[0-9a-zA-Z_.]+]] = {{(tail )?}}call ptr @autortfm_disable_sanitizer()
// CHECK:       call void @AnExternalFunction
// CHECK:       call void @autortfm_enable_sanitizer(ptr [[HANDLE]])
// CHECK-NOT:   autortfm_disable_sanitizer
// CHECK-NOT:   autortfm_enable_sanitizer
// CHECK-NOT:   autortfm_maybe_throw
// CHECK:       ret

// --- Closed clone: same single disable/enable pair + maybe_throw ---
// CHECK-LABEL: void @__RTFM.Caller(
// CHECK-NOT:   autortfm_record_write
// CHECK:       [[HANDLE:%[0-9a-zA-Z_.]+]] = {{(tail )?}}call ptr @autortfm_disable_sanitizer()
// CHECK-NOT:   autortfm_disable_sanitizer
// CHECK:       call void @AnExternalFunction
// CHECK:       call void @autortfm_enable_sanitizer(ptr [[HANDLE]])
// CHECK-NOT:   autortfm_enable_sanitizer
// CHECK:       call void @autortfm_maybe_throw()
// CHECK:       ret
extern "C" void Caller()
{
	OuterNoSanitize();
}
