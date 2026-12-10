// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Bug-fix regression test: a no-sanitize / internal-mode function whose
// body has a direct write to a non-alloca pointer must NOT emit
// autortfm_sanitizer_open_write for that write, even when the body is
// inlined into a sanitizer-relevant context.
//
// Prior to the fix, EmitSanitizerCalls() elided the bracket whenever the
// body contained no calls to sanitizer-enabled functions. That check
// missed direct writes, so a leaf no-sanitize helper of the form
// `void Set(int* p) { *p = 42; }` produced no bracket; once inlined into
// a closed clone (BaseMode=enable, mode-marker wraps inlined region as
// open/internal), the store landed in InstructionsToInstrument with no
// bracket cover and the visitor instrumented it.
//
// The fix unconditionally emits the bracket in EmitSanitizerCalls, lets
// the OpenSanitizerVisitor statically suppress the open_write emission
// for any store inside the bracket, and finally erases the bracket as
// dead via OpenSanitizerVisitor::EraseUnusedBrackets (since the
// suppressed store left no open_write call to suspend at runtime).

// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -fsanitize=autortfm -S -emit-llvm -O1 -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -fsanitize=autortfm -S -emit-llvm -O1 -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -fsanitize=autortfm -S -emit-llvm -O2 -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -fsanitize=autortfm -S -emit-llvm -O2 -o - %s | FileCheck %s %filecheck_options

#include "AutoRTFM.h"
#include <cstdint>

// --------------------------------------------------------------------------
// Case 1: open + no_sanitize leaf with a direct write, always_inline.
// In the closed clone (E -> O markers wrap the inlined region) the
// inlined store is statically suppressed by the bracket and then both
// the open_write and the bracket vanish.
// --------------------------------------------------------------------------

extern "C" [[clang::autortfm(autortfm_mode_open), clang::autortfm_no_sanitize, clang::always_inline]]
inline void OpenNoSanitizeWrite(uint32_t* Ptr)
{
	*Ptr = 0xC0FFEE;
}

// CHECK-LABEL: void @__RTFM.CallOpenNoSanitizeWrite(
// CHECK-NOT:   autortfm_sanitizer_open_write
// CHECK-NOT:   autortfm_disable_sanitizer
// CHECK-NOT:   autortfm_enable_sanitizer
// CHECK:       call void @autortfm_maybe_throw()
// CHECK:       ret
extern "C" void CallOpenNoSanitizeWrite(uint32_t* Ptr)
{
	OpenNoSanitizeWrite(Ptr);
}

// --------------------------------------------------------------------------
// Case 2: disable + no_sanitize leaf with a direct write, noinline.
// The function is visited with BaseMode=open, the bracket suppresses
// the open_write emission, and the redundant bracket is erased.
// --------------------------------------------------------------------------

// CHECK-LABEL: void @DisableNoSanitizeWrite(
// CHECK-NOT:   autortfm_sanitizer_open_write
// CHECK-NOT:   autortfm_disable_sanitizer
// CHECK-NOT:   autortfm_enable_sanitizer
// CHECK:       ret
extern "C" [[clang::autortfm(autortfm_mode_disable), clang::autortfm_no_sanitize, clang::noinline]]
void DisableNoSanitizeWrite(uint32_t* Ptr)
{
	*Ptr = 0xC0FFEE;
}

// --------------------------------------------------------------------------
// Case 3: internal-mode helper with a direct write inlined into an open
// caller. Internal-mode functions are not bracketed. When the sanitizer is
// enabled, the marker matrix emits begin_mode(internal) / end_mode(internal)
// around every non-internal -> internal call site (here O -> I), and after
// inlining those markers wrap the inlined region. ComputeInstructionModes then
// classifies the inlined store as internal-mode
// (not in TargetModes={open, disable}) so no autortfm_sanitizer_open_write is
// emitted, and the markers are stripped by ConvertModeMarkers without leaving
// any runtime call.
// --------------------------------------------------------------------------

[[clang::autortfm(autortfm_mode_internal), clang::always_inline]]
static void InternalWrite(uint32_t* Ptr)
{
	*Ptr = 0xCAFE;
}

// CHECK-LABEL: void @OpenCallsInternal(
// CHECK-NOT:   autortfm_sanitizer_open_write
// CHECK-NOT:   autortfm_disable_sanitizer
// CHECK-NOT:   autortfm_enable_sanitizer
// CHECK:       ret
extern "C" [[clang::autortfm(autortfm_mode_open), clang::noinline]]
void OpenCallsInternal(uint32_t* Ptr)
{
	InternalWrite(Ptr);
}
