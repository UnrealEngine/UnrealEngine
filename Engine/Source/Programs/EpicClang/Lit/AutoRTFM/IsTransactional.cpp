// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O3 -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -S -emit-llvm -O3 -o - %s | FileCheck %s %filecheck_options

#include "AutoRTFM.h"

// CHECK: define dso_local void @FoldsAway
// CHECK: tail call noundef {{(zeroext )?}}i1 @autortfm_is_context_status(i32 noundef 1)

// CHECK: define dso_local void @__RTFM.FoldsAway
// CHECK-NOT: @autortfm_is_context_status
// CHECK: void @autortfm_record_write
// CHECK-NEXT: store i8 42
// CHECK-NEXT: ret void
extern "C" void FoldsAway(char& X)
{
	if (AutoRTFM::IsTransactional())
	{
		X = 42;
	}
	else
	{
		X = 13;
	}
}

// CHECK: define dso_local void @InOpen
// CHECK: call noundef {{(zeroext )?}}i1 @autortfm_is_context_status(i32 noundef 1)
extern "C" void InOpen(char& X)
{
	AutoRTFM::Open([&]
	{
		if (AutoRTFM::IsTransactional())
		{
			X = 42;
		}
		else
		{
			X = 13;
		}
	});
}

// CHECK: define dso_local void @InOpenFn
// CHECK: tail call noundef {{(zeroext )?}}i1 @autortfm_is_context_status(i32 noundef 1)
extern "C" AUTORTFM_OPEN void InOpenFn(char& X)
{
	if (AutoRTFM::IsTransactional())
	{
		X = 42;
	}
	else
	{
		X = 13;
	}
}
