// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Tests that autortfm_disable_sanitizer / autortfm_enable_sanitizer are NOT
// emitted when -fsanitize=autortfm is not enabled.

// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O1 -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -S -emit-llvm -O1 -o - %s | FileCheck %s %filecheck_options

#include "AutoRTFM.h"

extern "C" void AnExternalFunction();

[[clang::autortfm(autortfm_mode_open), clang::autortfm_no_sanitize, clang::always_inline]]
inline void OpenNoSanitize()
{
	AnExternalFunction();
}

// CHECK-LABEL: void @Caller(
// CHECK-NOT:   autortfm_disable_sanitizer
// CHECK-NOT:   autortfm_enable_sanitizer
// CHECK:       ret

// CHECK-LABEL: void @__RTFM.Caller(
// CHECK-NOT:   autortfm_disable_sanitizer
// CHECK-NOT:   autortfm_enable_sanitizer
// CHECK:       call void @autortfm_maybe_throw()
// CHECK:       ret
extern "C" void Caller()
{
	OpenNoSanitize();
}
