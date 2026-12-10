// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ -fepictsan -fno-exceptions %linux_x64_options -S -emit-llvm -O1 -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fepictsan -fno-exceptions %linux_aarch64_options -S -emit-llvm -O1 -o - %s | FileCheck %s %filecheck_options

extern "C" void SomeFunction(int*);

// Verify that a load from a pointer is instrumented.
// CHECK-LABEL: define {{.*}} @Load
// CHECK: call void @__Instrument_Load(
// CHECK: load i32
// CHECK: ret
extern "C" int Load(int* P)
{
	return *P;
}

// Verify that a load from a non-captured stack variable is NOT instrumented.
// CHECK-LABEL: define {{.*}} @LoadFromLocal
// CHECK-NOT: call void @__Instrument_Load(
// CHECK: ret
extern "C" int LoadFromLocal()
{
	int X = 42;
	return X;
}
