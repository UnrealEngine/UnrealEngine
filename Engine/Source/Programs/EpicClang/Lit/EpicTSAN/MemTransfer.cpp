// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ -fepictsan -fno-exceptions %linux_x64_options -S -emit-llvm -O1 -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fepictsan -fno-exceptions %linux_aarch64_options -S -emit-llvm -O1 -o - %s | FileCheck %s %filecheck_options

extern "C" {
void* memcpy(void*, const void*, unsigned long);
void* memmove(void*, const void*, unsigned long);
void* memset(void*, int, unsigned long);
}

// Verify that memcpy is instrumented as both a load range and store range.
// CHECK-LABEL: define {{.*}} @MemCpy
// CHECK-DAG: call void @__Instrument_LoadRange(
// CHECK-DAG: call void @__Instrument_StoreRange(
// CHECK: ret
extern "C" void MemCpy(void* Dst, const void* Src, unsigned long Size)
{
	memcpy(Dst, Src, Size);
}

// Verify that memmove is instrumented as both a load range and store range.
// CHECK-LABEL: define {{.*}} @MemMove
// CHECK-DAG: call void @__Instrument_LoadRange(
// CHECK-DAG: call void @__Instrument_StoreRange(
// CHECK: ret
extern "C" void MemMove(void* Dst, const void* Src, unsigned long Size)
{
	memmove(Dst, Src, Size);
}

// Verify that memset is instrumented as a store range.
// CHECK-LABEL: define {{.*}} @MemSet
// CHECK: call void @__Instrument_StoreRange(
// CHECK-NOT: call void @__Instrument_LoadRange(
// CHECK: ret
extern "C" void MemSet(void* Dst, unsigned long Size)
{
	memset(Dst, 0, Size);
}
