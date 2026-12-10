// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Tests that autortfm_sanitizer_open_write is emitted for writes inside an
// inlined open-mode function in both the open caller AND the closed clone.
// When an open function is inlined into the closed clone, the write lands
// inside a begin_mode(open) skip region. The ClosedInstrumentationVisitor
// correctly skips record_write for this store, but autortfm_sanitizer_open_write
// must still be emitted so the runtime can detect conflicting open/closed writes.

// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -fsanitize=autortfm -S -emit-llvm -O1 -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -fsanitize=autortfm -S -emit-llvm -O1 -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -fsanitize=autortfm -S -emit-llvm -O2 -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -fsanitize=autortfm -S -emit-llvm -O2 -o - %s | FileCheck %s %filecheck_options

#include "AutoRTFM.h"

// An open function that writes to a pointer.
[[clang::autortfm(autortfm_mode_open), clang::always_inline]]
inline void OpenAssign(int* Pointer, int Value)
{
	*Pointer = Value;
}

// An internal function that calls an open function.
[[clang::autortfm(autortfm_mode_internal), clang::always_inline]]
inline void InternalCallsOpen(int* Pointer, int Value)
{
	OpenAssign(Pointer, Value);
}

// An open + no-sanitize function that calls an open function.
[[clang::autortfm(autortfm_mode_open), clang::autortfm_no_sanitize, clang::always_inline]]
inline void NoSanitizeCallsOpen(int* Pointer, int Value)
{
	OpenAssign(Pointer, Value);
}

// --------------------------------------------------------------------------
// Test 1: Inlined open write in both open caller and closed clone.
// --------------------------------------------------------------------------

// CHECK-LABEL: void @OpenCaller(
// CHECK:       call void @autortfm_sanitizer_open_write(
// CHECK:       ret

// CHECK-LABEL: void @__RTFM.OpenCaller(
// CHECK-NOT:   autortfm_record_write
// CHECK:       call void @autortfm_sanitizer_open_write(
// CHECK:       call void @autortfm_maybe_throw()
// CHECK:       ret
extern "C" void OpenCaller(int* P)
{
	OpenAssign(P, 42);
}

// --------------------------------------------------------------------------
// Test 2: internal-mode functions are NOT bracketed. Static suppression
// of any open code inlined into an internal helper comes from the marker
// matrix: every non-internal call site to an internal callee gets
// begin_mode(internal) / end_mode(internal) markers when the sanitizer
// is enabled. Once the internal body is inlined, those markers wrap the
// inlined region and ComputeInstructionModes classifies its instructions
// as internal-mode (not in TargetModes={open, disable}), so the visitor
// emits no sanitizer_open_write. Both the open caller (BaseMode=open)
// and the closed clone (BaseMode=enable) must suppress
// sanitizer_open_write for the inlined open write.
// --------------------------------------------------------------------------

// CHECK-LABEL: void @InternalCaller(
// CHECK-NOT:   autortfm_sanitizer_open_write
// CHECK:       ret

// CHECK-LABEL: void @__RTFM.InternalCaller(
// CHECK-NOT:   autortfm_record_write
// CHECK-NOT:   autortfm_sanitizer_open_write
// CHECK-NOT:   autortfm_maybe_throw
// CHECK:       ret
extern "C" void InternalCaller(int* P)
{
	InternalCallsOpen(P, 42);
}

// --------------------------------------------------------------------------
// Test 3: open_no_sanitize is sticky -- open nested inside
// open_no_sanitize should NOT get sanitizer_open_write.
// --------------------------------------------------------------------------

// CHECK-LABEL: void @NoSanitizeCaller(
// CHECK-NOT:   autortfm_sanitizer_open_write
// CHECK:       ret

// CHECK-LABEL: void @__RTFM.NoSanitizeCaller(
// CHECK-NOT:   autortfm_sanitizer_open_write
// CHECK:       call void @autortfm_maybe_throw()
// CHECK:       ret
extern "C" void NoSanitizeCaller(int* P)
{
	NoSanitizeCallsOpen(P, 42);
}
