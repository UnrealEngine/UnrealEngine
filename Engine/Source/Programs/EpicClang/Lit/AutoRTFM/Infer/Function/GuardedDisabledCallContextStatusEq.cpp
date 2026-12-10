// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O0 -o - %s 2>&1 | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -S -emit-llvm -O0 -o - %s 2>&1 | FileCheck %s %filecheck_options

// Exercises the `GetContextStatus() == on_track` (and `!=`) comparison
// patterns as open-only-block guards. An infer function that calls a
// disabled function only when not on-track should infer to enable.
//
// The four functions below cover:
//   * C++ wrapper ContextStatus() compared with EContextStatus::OnTrack
//   * C++ wrapper ContextStatus() compared with !=
//   * Raw C-API autortfm_get_context_status() compared with autortfm_status_on_track
//   * Raw C-API autortfm_get_context_status() compared with !=

// CHECK-NOT: autortfm_mode_disable{{.*}}InferWithEqOnTrack
// CHECK-NOT: autortfm_mode_disable{{.*}}InferWithNeOnTrack
// CHECK-NOT: autortfm_mode_disable{{.*}}InferWithCApiEqOnTrack
// CHECK-NOT: autortfm_mode_disable{{.*}}InferWithCApiNeOnTrack

// All four infer functions should resolve to enable and receive closed clones.
// CHECK-DAG: void @__RTFM.InferWithEqOnTrack()
// CHECK-DAG: void @__RTFM.InferWithNeOnTrack()
// CHECK-DAG: void @__RTFM.InferWithCApiEqOnTrack()
// CHECK-DAG: void @__RTFM.InferWithCApiNeOnTrack()

#include "AutoRTFM.h"

extern "C" AUTORTFM_DISABLE void DisabledFunction();

// if-then closed; disabled call lives in the else (open) arm.
extern "C" AUTORTFM_INFER void InferWithEqOnTrack()
{
	if (AutoRTFM::ContextStatus() == AutoRTFM::EContextStatus::OnTrack)
	{
		// closed arm
	}
	else
	{
		DisabledFunction();
	}
}

// if-then open; disabled call in the then arm.
extern "C" AUTORTFM_INFER void InferWithNeOnTrack()
{
	if (AutoRTFM::ContextStatus() != AutoRTFM::EContextStatus::OnTrack)
	{
		DisabledFunction();
	}
}

// Same patterns but using the raw C-API.
extern "C" AUTORTFM_INFER void InferWithCApiEqOnTrack()
{
	if (autortfm_get_context_status() == autortfm_status_on_track)
	{
	}
	else
	{
		DisabledFunction();
	}
}

extern "C" AUTORTFM_INFER void InferWithCApiNeOnTrack()
{
	if (autortfm_get_context_status() != autortfm_status_on_track)
	{
		DisabledFunction();
	}
}

extern "C" void Caller()
{
	InferWithEqOnTrack();
	InferWithNeOnTrack();
	InferWithCApiEqOnTrack();
	InferWithCApiNeOnTrack();
}
