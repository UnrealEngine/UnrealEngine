// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O3 -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -S -emit-llvm -O3 -o - %s | FileCheck %s %filecheck_options
// RUN: clang-cl %windows_options -fautortfm /c -Xclang -emit-llvm /O2 /Fo%t_winO2.ll %s && FileCheck %s %filecheck_options --input-file=%t_winO2.ll

#include "AutoRTFM.h"


// CHECK-LABEL: define dso_local i32 @RedirectedHeapIntRead
// CHECK:       load i32, ptr addrspace(42) %[[P:[0-9a-zA-Z_.]+]], align 4
//
// CHECK-LABEL: define dso_local i32 @__RTFM.RedirectedHeapIntRead
// CHECK:       %[[PAsInt:[0-9a-zA-Z_.]+]] = ptrtoint ptr addrspace(42) %[[P:[0-9a-zA-Z_.]+]] to i64
// CHECK:       call i32 @autortfm_redirected_load_4(i32 42, i64 %[[PAsInt]], i1 false)
extern "C" int RedirectedHeapIntRead(int __attribute__((address_space(42)))* P)
{
	return P[0];
}

// CHECK-LABEL: define dso_local void @RedirectedHeapIntWrite
// CHECK:       store i32 %[[ArrayIdx:[0-9a-zA-Z_.]+]], ptr addrspace(42) %[[P:[0-9a-zA-Z_.]+]], align 4
//
// CHECK-LABEL: define dso_local void @__RTFM.RedirectedHeapIntWrite
// CHECK:       %[[PAsInt:[0-9a-zA-Z_.]+]] = ptrtoint ptr addrspace(42) %[[ArrayIdx:[0-9a-zA-Z_.]+]] to i64
// CHECK:       call void @autortfm_redirected_store_4(i32 42, i64 %[[PAsInt]], i32 %[[V:[0-9a-zA-Z_.]+]])
extern "C" void RedirectedHeapIntWrite(int __attribute__((address_space(42)))* P, int V)
{
	P[2] = V;
}

// CHECK-LABEL: define dso_local double @RedirectedHeapDoubleRead
// CHECK:       load double, ptr addrspace(42) %[[P:[0-9a-zA-Z_.]+]], align 8
//
// CHECK-LABEL: define dso_local double @__RTFM.RedirectedHeapDoubleRead
// CHECK:       %[[PAsInt:[0-9a-zA-Z_.]+]] = ptrtoint ptr addrspace(42) %[[P:[0-9a-zA-Z_.]+]] to i64
// CHECK:       call i64 @autortfm_redirected_load_8(i32 42, i64 %[[PAsInt]], i1 false)
extern "C" double RedirectedHeapDoubleRead(double __attribute__((address_space(42)))* P)
{
	return P[0];
}

// CHECK-LABEL: define dso_local void @RedirectedHeapDoubleWrite
// CHECK:       store double %[[V:[0-9a-zA-Z_.]+]], ptr addrspace(42) %[[ArrayIdx:[0-9a-zA-Z_.]+]], align 8
//
// CHECK-LABEL: define dso_local void @__RTFM.RedirectedHeapDoubleWrite
// CHECK:       %[[PAsInt:[0-9a-zA-Z_.]+]] = ptrtoint ptr addrspace(42) %[[ArrayIdx:[0-9a-zA-Z_.]+]] to i64
// CHECK:       %[[Bitcast:[0-9a-zA-Z_.]+]] = bitcast double %[[V:[0-9a-zA-Z_.]+]] to i64
// CHECK:       call void @autortfm_redirected_store_8(i32 42, i64 %[[PAsInt]], i64 %[[Bitcast]])
extern "C" void RedirectedHeapDoubleWrite(double __attribute__((address_space(42)))* P, double V)
{
	P[2] = V;
}
