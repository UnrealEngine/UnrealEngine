// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Tests that begin_mode/end_mode markers work correctly with exceptions.
//
// With exceptions enabled on Linux: the EarlyPass adds cleanup pads for calls
// inside mode regions, ensuring end_mode (and thus enable_sanitizer) runs on
// the unwind path. Linux uses Itanium EH (landingpad+resume).
//
// On Windows with /EHsc: clang-cl marks noinline functions without try/catch
// as nounwind (they don't handle exceptions themselves), so no cleanup is
// added at the function level. The cleanup is handled when the function is
// inlined into a caller with try/catch.
//
// Without exceptions: no cleanup is added anywhere.

// --- Linux with exceptions ---
// RUN: clang++ -fautortfm -fsanitize=autortfm %linux_x64_options -S -emit-llvm -O1 -o - %s | FileCheck %s %filecheck_options --check-prefixes=LINUX-EH
// RUN: clang++ -fautortfm -fsanitize=autortfm %linux_x64_options -S -emit-llvm -O2 -o - %s | FileCheck %s %filecheck_options --check-prefixes=LINUX-EH

// --- Linux without exceptions ---
// RUN: clang++ -fautortfm -fsanitize=autortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O1 -o - %s | FileCheck %s %filecheck_options --check-prefixes=NOUNWIND
// RUN: clang++ -fautortfm -fsanitize=autortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O2 -o - %s | FileCheck %s %filecheck_options --check-prefixes=NOUNWIND

// --- Windows with /EHsc ---
// On Windows /EHsc, noinline functions without try/catch are marked nounwind
// by clang-cl, so AddModeCleanupForExceptions skips them. The output matches
// the no-EH pattern for these specific noinline test functions. Note: this
// would differ for always_inline functions or functions with destructors.
// RUN: clang-cl %windows_options /EHsc -fautortfm -fsanitize=autortfm /c -Xclang -emit-llvm /O1 /Fo%t_winEH.ll %s && FileCheck %s %filecheck_options --input-file=%t_winEH.ll --check-prefixes=NOUNWIND

// --- Windows without exceptions ---
// RUN: clang-cl %windows_options -fautortfm -fsanitize=autortfm /c -Xclang -emit-llvm /O1 /Fo%t_winNoEH.ll %s && FileCheck %s %filecheck_options --input-file=%t_winNoEH.ll --check-prefixes=NOUNWIND

#include "AutoRTFM.h"

extern "C" void MayThrow();

// --------------------------------------------------------------------------
// Test 1: open + no-sanitize function that calls a potentially-throwing
// function.
// --------------------------------------------------------------------------

[[clang::autortfm(autortfm_mode_open), clang::autortfm_no_sanitize, clang::noinline]]
void OpenNoSanitizeCallsMayThrow()
{
	MayThrow();
}

// Linux with exceptions: Itanium EH cleanup (landingpad + resume).
// enable_sanitizer appears on both normal and unwind paths.
// LINUX-EH-LABEL: define {{.*}}OpenNoSanitizeCallsMayThrow
// LINUX-EH:       call ptr @autortfm_disable_sanitizer()
// LINUX-EH:       invoke void @MayThrow()
// LINUX-EH:       call void @autortfm_enable_sanitizer(ptr
// LINUX-EH:       landingpad
// LINUX-EH:       call void @autortfm_enable_sanitizer(ptr
// LINUX-EH:       resume

// Nounwind functions: plain call, no EH. This covers Linux -fno-exceptions
// and Windows /EHsc noinline (both result in nounwind functions).
// NOUNWIND-LABEL:    define {{.*}}OpenNoSanitizeCallsMayThrow
// NOUNWIND:          call ptr @autortfm_disable_sanitizer()
// NOUNWIND-NOT:      invoke
// NOUNWIND-NOT:      landingpad
// NOUNWIND-NOT:      cleanuppad
// NOUNWIND-NOT:      resume
// NOUNWIND-NOT:      cleanupret
// NOUNWIND:          call void @autortfm_enable_sanitizer(ptr
// NOUNWIND:          ret void

// --------------------------------------------------------------------------
// Test 2: open function.
// --------------------------------------------------------------------------

[[clang::autortfm(autortfm_mode_open), clang::noinline]]
void OpenCallsMayThrow()
{
	MayThrow();
}

// Linux with exceptions: the mode cleanup pad is stripped as a no-op,
// and SimplifyCFG folds the empty cleanup, converting invoke to call.
// LINUX-EH-LABEL: define {{.*}}OpenCallsMayThrow
// LINUX-EH:       call void @MayThrow()

// Nounwind: plain call, no EH.
// NOUNWIND-LABEL:    define {{.*}}OpenCallsMayThrow
// NOUNWIND-NOT:      invoke
// NOUNWIND-NOT:      landingpad
// NOUNWIND-NOT:      cleanuppad
// NOUNWIND:          ret void
