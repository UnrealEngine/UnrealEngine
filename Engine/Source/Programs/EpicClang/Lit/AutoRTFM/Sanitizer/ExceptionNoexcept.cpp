// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Tests that noexcept functions do NOT get autortfm_mode_cleanup pads,
// even when CXXExceptions is enabled. The invoke+landingpad in noexcept
// functions is clang's standard terminate-on-throw mechanism, not our
// mode cleanup.

// --- Linux with exceptions ---
// RUN: clang++ -fautortfm %linux_x64_options -S -emit-llvm -O1 -o - %s | FileCheck %s %filecheck_options --check-prefixes=NOEXCEPT,THROWS

// --- Windows /EHsc ---
// RUN: clang-cl %windows_options /EHsc -fautortfm /c -Xclang -emit-llvm /O1 /Fo%t_win.ll %s && FileCheck %s %filecheck_options --input-file=%t_win.ll --check-prefixes=NOEXCEPT

#include "AutoRTFM.h"

extern "C" void MayThrow();

// A noexcept internal function -- must NOT get autortfm_mode_cleanup.
// Clang generates its own invoke+terminate for noexcept, which is fine.
[[clang::autortfm(autortfm_mode_internal), clang::noinline]]
void InternalNoexcept() noexcept
{
	MayThrow();
}

// NOEXCEPT-LABEL: define {{.*}}InternalNoexcept
// NOEXCEPT-NOT:   autortfm_mode_cleanup
// NOEXCEPT-NOT:   autortfm_end_mode
// NOEXCEPT:       ret

// A non-noexcept open function -- SHOULD get cleanup on Linux.
[[clang::autortfm(autortfm_mode_open), clang::noinline]]
void OpenMayThrow()
{
	MayThrow();
}

// The open function's mode cleanup pad is stripped as a no-op by
// ConvertModeMarkers, and SimplifyCFG folds the empty cleanup away,
// converting the invoke to a plain call.
// THROWS-LABEL: define {{.*}}OpenMayThrow
// THROWS:       call void @MayThrow()
// THROWS:       ret
