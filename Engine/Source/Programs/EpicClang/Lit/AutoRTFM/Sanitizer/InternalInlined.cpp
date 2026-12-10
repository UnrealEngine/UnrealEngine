// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Tests that when an internal-mode function is inlined into an enable-mode
// caller, the open sanitizer does NOT emit autortfm_sanitizer_open_write()
// for the inlined writes.  Internal functions are documented as being ignored
// by the sanitizer (see autortfm_mode_internal in Constants.h).

// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -fsanitize=autortfm -S -emit-llvm -O2 -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -fsanitize=autortfm -S -emit-llvm -O2 -o - %s | FileCheck %s %filecheck_options
// RUN: clang-cl %windows_options -fautortfm /c -fsanitize=autortfm -Xclang -emit-llvm /O2 /Fo%t_winO2.ll %s && FileCheck %s %filecheck_options --input-file=%t_winO2.ll

#include "AutoRTFM/Constants.h"
#include <cstdint>

// A small internal-mode function that the optimizer will inline.
[[clang::autortfm(autortfm_mode_internal)]] static void InternalHelper(uint32_t* Ptr)
{
    *Ptr = 42;
}

// After inlining, the store from InternalHelper lands inside the caller.
// The begin_mode(INTERNAL) / end_mode markers from EmitModeMarkers() survive
// inlining and should cause the open sanitizer to skip the inlined store.
//
// CHECK-LABEL: define {{.*}} @CallsInternal
// CHECK-NOT:   @autortfm_sanitizer_open_write
// CHECK:       ret void
extern "C" void CallsInternal(uint32_t* Ptr)
{
    InternalHelper(Ptr);
}
