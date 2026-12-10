// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -fsanitize=address -S -emit-llvm -O3 -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -fsanitize=address -S -emit-llvm -O3 -o - %s | FileCheck %s %filecheck_options

#include "AutoRTFM.h"

#include <cstring>

// CHECK: define dso_local {{(signext )?}}i8 @__RTFM.Load
// CHECK: call void @__asan_report_load1
extern "C" char Load(char& X)
{
	return X;
}

// CHECK: define dso_local void @__RTFM.Store
// CHECK: call void @__asan_report_store1
extern "C" void Store(char& X)
{
	X = 42;
}

// CHECK: define dso_local void @__RTFM.MemCpy
// CHECK: call void @autortfm_memcpy
extern "C" void MemCpy(void* Out, void* In, size_t Size)
{
	::memcpy(Out, In, Size);
}

// CHECK: define dso_local void @__RTFM.MemMove
// CHECK: call void @autortfm_memmove
extern "C" void MemMove(void* Out, void* In, size_t Size)
{
	::memmove(Out, In, Size);
}

// CHECK: define dso_local void @__RTFM.MemSet
// CHECK: call void @autortfm_memset
extern "C" void MemSet(void* Out, size_t Size, char Value)
{
	::memset(Out, Value, Size);
}
