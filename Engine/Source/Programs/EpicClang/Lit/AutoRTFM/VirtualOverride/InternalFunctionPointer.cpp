// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Internal-mode counterpart to OpenFunctionPointer.cpp. The same fix
// (EarlyPass's EmitModeTrampolinesForAddressTakes) covers internal-mode
// functions: indirect uses of an internal-mode function go through a
// mode trampoline that brackets the call with begin_mode(internal) /
// end_mode(internal) markers.
//
// Internal mode differs from open mode in two ways at the boundary:
//   1. end_mode(internal) is stripped by ConvertModeMarkers - there is
//      no autortfm_maybe_throw at internal<->closed transitions.
//   2. ClosedInstrumentationVisitor recognises the internal marker
//      scope and skips record_write for stores inside it; the
//      OpenSanitizerVisitor likewise skips autortfm_sanitizer_open_write.
//
// This test asserts that an inlined-from-function-pointer internal
// store does NOT get a record_write in the closed clone, demonstrating
// the fix works for internal mode as well.

// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O3 -o - %s 2>&1 | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -S -emit-llvm -O3 -o - %s 2>&1 | FileCheck %s %filecheck_options

#include "AutoRTFM/Defines.h"

[[clang::autortfm(autortfm_mode_internal)]]
void InternalFn(int* Pointer)
{
    *Pointer = 42;
}

extern "C" void ClosedFn(int* Pointer)
{
    void (*Fp)(int*) = InternalFn;
    Fp(Pointer);
}

// The closed clone contains the inlined internal store WITHOUT
// autortfm_record_write (it's recognised as an internal-mode region).
// Internal-mode transitions do not emit autortfm_maybe_throw.
// CHECK-LABEL: define {{.*}} @__RTFM.ClosedFn(
// CHECK-NOT:     call void @autortfm_record_write
// CHECK-NOT:     call void @autortfm_maybe_throw
// CHECK:         ret void
