// Copyright Epic Games, Inc. All Rights Reserved.

// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O3 -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -S -emit-llvm -O3 -o - %s | FileCheck %s %filecheck_options

#include "AutoRTFM.h"

// CHECK: define {{(dso_local )?}}{{(zeroext )?}}i8 @FoldsAwayInClosed()
// CHECK: tail call i32 @autortfm_get_context_status()

// CHECK: define {{(dso_local )?}}{{(zeroext )?}}i8 @__RTFM.FoldsAwayInClosed()
// CHECK-NOT: @autortfm_get_context_status
// CHECK: ret i8 1
extern "C" AutoRTFM::EContextStatus FoldsAwayInClosed()
{
	return AutoRTFM::ContextStatus();
}
