// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Verify that WITHOUT -fepictsan, no instrumentation occurs.
// RUN: clang++ -fno-exceptions %linux_x64_options -S -emit-llvm -O1 -o - %s | FileCheck %s %filecheck_options

extern "C" void SomeFunction(int*);

// CHECK-LABEL: define {{.*}} @NoInstrumentation
// CHECK-NOT: call void @__Instrument_Store(
// CHECK-NOT: call void @__Instrument_Load(
// CHECK-NOT: call void @__Instrument_FuncEntry(
// CHECK-NOT: call void @__Instrument_FuncExit(
// CHECK: ret
extern "C" int NoInstrumentation(int* P)
{
	*P = 42;
	return *P;
}
