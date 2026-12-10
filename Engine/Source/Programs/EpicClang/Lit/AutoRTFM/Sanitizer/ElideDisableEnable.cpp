// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Tests that autortfm_disable_sanitizer() / autortfm_enable_sanitizer() calls
// are elided when the bracket interior cannot dynamically execute any
// autortfm_sanitizer_open_write() call.
//
// The bracket exists at runtime to make any open_write() call inside it a
// no-op. If the visitor can statically prove no open_write() will execute
// inside the bracket, the bracket is redundant and gets erased by
// OpenSanitizerVisitor::EraseUnusedBrackets:
//
//   - Stores / atomics / memintrinsics inside the bracket: the visitor
//     statically suppresses its open_write() emission (visit() skips
//     dispatch when the instruction is inside a bracket), so there is no
//     open_write() call to fire at runtime.
//   - Intrinsic calls (memcpy, masked store, etc.): their lowering does
//     not contain open_write().
//   - Calls to AutoRTFMNoSanitize callees: the callee carries its own
//     bracket, so its body never reaches an open_write() at runtime.
//   - Calls to internal-mode callees: internal-mode bodies are visited
//     with BaseMode=internal, which is not in TargetModes={open, disable},
//     so the visitor never emits open_write() calls inside them.
//
// Only direct calls to regular (non-no_sanitize, non-internal) callees and
// indirect calls keep the bracket alive, since their body may execute
// open_write() calls.

// RUN: clang++ -fautortfm -fno-exceptions -fsanitize=autortfm %linux_x64_options -S -emit-llvm -O1 -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions -fsanitize=autortfm %linux_aarch64_options -S -emit-llvm -O1 -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions -fsanitize=autortfm %linux_x64_options -S -emit-llvm -O2 -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions -fsanitize=autortfm %linux_aarch64_options -S -emit-llvm -O2 -o - %s | FileCheck %s %filecheck_options

// Sanitizer-specific checks: verify sanitizer_open_write is suppressed in
// no-sanitize function bodies.
// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -fsanitize=autortfm -S -emit-llvm -O1 -o - %s | FileCheck %s %filecheck_options --check-prefix=SANI

#include "AutoRTFM.h"

extern "C" void AnExternalFunction();
extern "C" [[clang::autortfm(autortfm_mode_open), clang::autortfm_no_sanitize]] void AnotherNoSanitizeFunction();

// --------------------------------------------------------------------------
// No-sanitize region with a direct write to a non-alloca pointer (the
// function-arg `X`). The visitor statically suppresses the
// autortfm_sanitizer_open_write() emission for the inlined store, so the
// bracket has nothing to suspend at runtime and is erased.
// --------------------------------------------------------------------------

extern "C" [[clang::autortfm(autortfm_mode_open), clang::autortfm_no_sanitize, clang::always_inline]] inline void NoSanitizeNoCalls(char& X)
{
	X = 42;
}

// CHECK-LABEL: void @__RTFM.CallNoCalls(
// CHECK-NOT:   autortfm_record_write
// CHECK-NOT:   autortfm_sanitizer_open_write
// CHECK-NOT:   autortfm_disable_sanitizer
// CHECK-NOT:   autortfm_enable_sanitizer
// CHECK:       call void @autortfm_maybe_throw()
// CHECK:       ret
extern "C" void CallNoCalls(char& X)
{
	NoSanitizeNoCalls(X);
}

// --------------------------------------------------------------------------
// Only no-sanitize callees --optimization fires.
// --------------------------------------------------------------------------

extern "C" [[clang::autortfm(autortfm_mode_open), clang::autortfm_no_sanitize, clang::always_inline]] inline void NoSanitizeCallsNoSanitize()
{
	AnotherNoSanitizeFunction();
}

// CHECK-LABEL: void @__RTFM.CallOnlyNoSanitize(
// CHECK-NOT:   autortfm_record_write
// CHECK-NOT:   autortfm_disable_sanitizer
// CHECK-NOT:   autortfm_enable_sanitizer
// CHECK:       call void @AnotherNoSanitizeFunction
// CHECK:       call void @autortfm_maybe_throw()
// CHECK:       ret
extern "C" void CallOnlyNoSanitize()
{
	NoSanitizeCallsNoSanitize();
}

// --------------------------------------------------------------------------
// Regular (enabled) callee --optimization does NOT fire.
// disable_sanitizer / enable_sanitizer must still be present.
// --------------------------------------------------------------------------

extern "C" [[clang::autortfm(autortfm_mode_open), clang::autortfm_no_sanitize, clang::always_inline]] inline void NoSanitizeCallsRegular()
{
	AnExternalFunction();
}

// CHECK-LABEL: void @__RTFM.CallRegular(
// CHECK-NOT:   autortfm_record_write
// CHECK:       [[HANDLE:%[0-9a-zA-Z_.]+]] = {{(tail )?}}call ptr @autortfm_disable_sanitizer()
// CHECK:       call void @AnExternalFunction
// CHECK:       call void @autortfm_enable_sanitizer(ptr [[HANDLE]])
// CHECK:       call void @autortfm_maybe_throw()
// CHECK:       ret
extern "C" void CallRegular()
{
	NoSanitizeCallsRegular();
}

// --------------------------------------------------------------------------
// disable + no-sanitize with a direct write. The visitor visits the
// function (BaseMode=open), suppresses the open_write() for the store via
// the bracket, and then the bracket is erased as redundant — no
// open_write() call survives in the body to require runtime suspension.
// --------------------------------------------------------------------------

// CHECK-LABEL: void @DisableNoSanitizeNoCalls(
// CHECK-NOT:   autortfm_sanitizer_open_write
// CHECK-NOT:   autortfm_disable_sanitizer
// CHECK-NOT:   autortfm_enable_sanitizer
// CHECK:       ret
extern "C" [[clang::autortfm(autortfm_mode_disable), clang::autortfm_no_sanitize]] void DisableNoSanitizeNoCalls(char& X)
{
	X = 42;
}

// --------------------------------------------------------------------------
// disable_no_sanitize with a regular callee --optimization
// does NOT fire.
// --------------------------------------------------------------------------

// CHECK-LABEL: void @DisableNoSanitizeCallsRegular(
// CHECK:       [[HANDLE:%[0-9a-zA-Z_.]+]] = {{(tail )?}}call ptr @autortfm_disable_sanitizer()
// CHECK:       call void @AnExternalFunction
// CHECK:       call void @autortfm_enable_sanitizer(ptr [[HANDLE]])
// CHECK:       ret
extern "C" [[clang::autortfm(autortfm_mode_disable), clang::autortfm_no_sanitize]] void DisableNoSanitizeCallsRegular()
{
	AnExternalFunction();
}

// --------------------------------------------------------------------------
// Verify sanitizer_open_write is still suppressed for stores
// inside a no-sanitize region (existing behavior preserved).
// Use a noinline function so it survives in the output.
// --------------------------------------------------------------------------

extern "C" [[clang::autortfm(autortfm_mode_open), clang::autortfm_no_sanitize, clang::noinline]] void NoSanitizeNoCallsNoInline(char& X)
{
	X = 42;
}

// SANI-LABEL: void @NoSanitizeNoCallsNoInline(
// SANI-NOT:   autortfm_sanitizer_open_write
// SANI:       ret
