// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Tests that internal-mode functions do NOT receive
// autortfm_disable_sanitizer / autortfm_enable_sanitizer brackets, and
// that the OpenSanitizerVisitor still keeps their bodies clean of
// autortfm_sanitizer_open_write emission.
//
// EmitSanitizerCalls skips internal-mode functions (see its comment for
// the rationale). Static suppression instead comes from two sources:
// the marker matrix emits begin_mode(internal) markers at every
// non-internal -> internal call site when the sanitizer is enabled, so
// any inlined internal body is still recognised by
// ComputeInstructionModes, and the OpenSanitizerVisitor walks each
// non-inlined internal-mode function with BaseMode=internal so it
// never instruments writes inside.

// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -fsanitize=autortfm -S -emit-llvm -O1 -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -fsanitize=autortfm -S -emit-llvm -O1 -o - %s | FileCheck %s %filecheck_options

#include "AutoRTFM.h"
#include <cstdint>

// An internal-mode helper with a direct write. With brackets, this
// body would be wrapped in disable_sanitizer/enable_sanitizer at
// function entry / exit. Without brackets, the body must still be
// statically clean: the visitor's BaseMode=internal classification
// excludes the store from InstructionsToInstrument, so no
// autortfm_sanitizer_open_write is emitted.
//
// CHECK-LABEL: void @InternalLeafWrite(
// CHECK-NOT:   autortfm_disable_sanitizer
// CHECK-NOT:   autortfm_enable_sanitizer
// CHECK-NOT:   autortfm_sanitizer_open_write
// CHECK:       ret
extern "C" [[clang::autortfm(autortfm_mode_internal), clang::noinline]]
void InternalLeafWrite(uint32_t* Ptr)
{
	*Ptr = 0xDEAD;
}

// An internal-mode helper that calls a regular (sanitized) external
// function. The external call would have been the only reason for a
// runtime bracket (to suspend any sanitizer_open_write inside the
// callee), but with internal-mode bodies unbracketed the call is
// emitted directly.
//
// CHECK-LABEL: void @InternalCallsExternal(
// CHECK-NOT:   autortfm_disable_sanitizer
// CHECK-NOT:   autortfm_enable_sanitizer
// CHECK:       call void @SomeExternalFunction
// CHECK:       ret
extern "C" void SomeExternalFunction();
extern "C" [[clang::autortfm(autortfm_mode_internal), clang::noinline]]
void InternalCallsExternal()
{
	SomeExternalFunction();
}
