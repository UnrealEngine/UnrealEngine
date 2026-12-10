// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Tests that autortfm_get_context_status() and autortfm_is_context_status()
// are NOT constant-folded when they appear inside an inlined open function
// within a closed clone. In open context, the context status depends on
// runtime state and cannot be assumed to be autortfm_status_on_track.

// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O1 -o - %s | FileCheck %s %filecheck_options

#include "AutoRTFM.h"

extern "C" void OnTrackPath();
extern "C" void NotOnTrackPath();

// An open function that checks context status at runtime.
// In open context, the status is NOT necessarily on_track.
extern "C" AUTORTFM_OPEN UE_AUTORTFM_FORCEINLINE inline void OpenCheckStatus()
{
	if (autortfm_is_context_status(autortfm_status_on_track))
	{
		OnTrackPath();
	}
	else
	{
		NotOnTrackPath();
	}
}

// In the closed clone, after inlining OpenCheckStatus, both paths must survive.
// The autortfm_is_context_status() call is inside an open region and must NOT
// be constant-folded to true.
//
// CHECK-LABEL: void @__RTFM.Caller()
// CHECK:       call {{.*}}OnTrackPath
// CHECK:       call {{.*}}NotOnTrackPath
extern "C" void Caller()
{
	OpenCheckStatus();
}
