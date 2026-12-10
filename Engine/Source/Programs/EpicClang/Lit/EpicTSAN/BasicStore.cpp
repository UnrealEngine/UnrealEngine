// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ -fepictsan -fno-exceptions %linux_x64_options -S -emit-llvm -O1 -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fepictsan -fno-exceptions %linux_aarch64_options -S -emit-llvm -O1 -o - %s | FileCheck %s %filecheck_options

extern "C" void SomeFunction(int*);

// Verify that a simple store is instrumented.
// CHECK-LABEL: define {{.*}} @Store
// CHECK: call void @__Instrument_Store(
// CHECK: store i32
// CHECK: ret
extern "C" void Store(int* P)
{
	*P = 42;
}

// Verify that a store to a stack-local variable that is never captured
// is NOT instrumented (stack optimization).
// CHECK-LABEL: define {{.*}} @StoreToLocal
// CHECK-NOT: call void @__Instrument_Store(
// CHECK: ret
extern "C" int StoreToLocal()
{
	int X = 42;
	return X;
}

// Verify that a store to a captured stack variable IS instrumented.
// CHECK-LABEL: define {{.*}} @StoreToCapturedLocal
// CHECK: call void @__Instrument_Store(
// CHECK: ret
extern "C" void StoreToCapturedLocal()
{
	int X = 42;
	SomeFunction(&X);
	X = 13;
}
