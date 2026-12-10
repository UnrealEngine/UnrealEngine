// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ -fepictsan -fno-exceptions %linux_x64_options -S -emit-llvm -O1 -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fepictsan -fno-exceptions %linux_aarch64_options -S -emit-llvm -O1 -o - %s | FileCheck %s %filecheck_options

// Verify that instrumented functions get entry/exit hooks.
// CHECK-LABEL: define {{.*}} @InstrumentedFunction
// CHECK: call void @__Instrument_FuncEntry(
// CHECK: call void @__Instrument_Store(
// CHECK: call void @__Instrument_FuncExit()
// CHECK: ret
extern "C" void InstrumentedFunction(int* P)
{
	*P = 42;
}
