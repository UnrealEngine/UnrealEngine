// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O3 -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -S -emit-llvm -O3 -o - %s | FileCheck %s %filecheck_options

#include "AutoRTFM.h"

#include <cstring>

// CHECK: define dso_local void @__RTFM.Copy
// CHECK: call  void @autortfm_memcpy
extern "C" void Copy(void* A, void* B, size_t S)
{
	memcpy(A, B, S);
}

// CHECK: define dso_local void @__RTFM.Move
// CHECK: call  void @autortfm_memmove
extern "C" void Move(void* A, void* B, size_t S)
{
	memmove(A, B, S);
}

// CHECK: define dso_local void @__RTFM.Set
// CHECK: call  void @autortfm_memset
extern "C" void Set(void* A, char V, size_t S)
{
	memset(A, V, S);
}
