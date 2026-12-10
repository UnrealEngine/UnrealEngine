// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Tests that autortfm_is_closed() is correctly replaced with false when it
// appears inside an inlined open function within a closed clone.
//
// When MutexLock (open) and FakeMutex::Lock (enable, with IsClosed check) are
// both inlined into Caller, the closed clone __RTFM.Caller contains the
// IsClosed() call inside a begin_mode(open) region. PostProcessAutoRTFMCalls
// must consult mode markers, not just IFM.IsInstrumented(Parent), to determine
// whether IsClosed() should be replaced with true or false.

// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O1 -o - %s | FileCheck %s %filecheck_options

#include "AutoRTFM.h"

extern "C" void ShouldNotBeCalled();
extern "C" void ActualWork();

// Simulates FMutex::Lock() — an enable function with an IsClosed() guard.
UE_AUTORTFM_FORCEINLINE inline void FakeMutexLock()
{
	if (autortfm_is_closed())
	{
		ShouldNotBeCalled();
	}
	ActualWork();
}

// Simulates FState::MutexLock() — an open function that calls the mutex lock.
extern "C" AUTORTFM_OPEN UE_AUTORTFM_FORCEINLINE inline void OpenMutexLock()
{
	FakeMutexLock();
}

// In the closed clone, after inlining OpenMutexLock and FakeMutexLock,
// the IsClosed() call is inside a begin_mode(open) region.
// It must be replaced with false, so ShouldNotBeCalled is eliminated.
//
// CHECK-LABEL: void @__RTFM.Caller()
// CHECK-NOT:   ShouldNotBeCalled
// CHECK:       call void @ActualWork
// CHECK:       call void @autortfm_maybe_throw
// CHECK:       ret
extern "C" void Caller()
{
	OpenMutexLock();
}
