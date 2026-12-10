// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ -fautortfm -fno-exceptions -mllvm -autortfm-early-instrumentation %linux_x64_options -S -emit-llvm -O3 -o - %s | FileCheck %s %filecheck_options --implicit-check-not=autortfm.closed --implicit-check-not=autortfm-closed --implicit-check-not=autortfm.recorded
// RUN: clang++ -fautortfm -fno-exceptions -mllvm -autortfm-early-instrumentation %linux_aarch64_options -S -emit-llvm -O3 -o - %s | FileCheck %s %filecheck_options --implicit-check-not=autortfm.closed --implicit-check-not=autortfm-closed --implicit-check-not=autortfm.recorded
// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O3 -o - %s | FileCheck %s %filecheck_options

// In the early instrumentation mode an open function is optimized across calls
// as it is in the default mode. An internal function that is only ever called
// directly is given the fast calling convention and has its pointer argument
// promoted to a value. Nothing the early mode records for itself is left in the
// output.

// CHECK: define internal fastcc {{.*}}i32 @_ZL4ReadPKi(i32 %{{[0-9a-zA-Z_.]+}})

static __attribute__((noinline)) int Read(const int* P)
{
	return *P + 1;
}

extern "C" int Caller(int V)
{
	return Read(&V);
}
