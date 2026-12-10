// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ -fno-exceptions -fautortfm -Xclang -mllvm -Xclang -autortfm-coverage %linux_x64_options -S -emit-llvm -O2 -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fno-exceptions -fautortfm -Xclang -mllvm -Xclang -autortfm-coverage %linux_aarch64_options -S -emit-llvm -O2 -o - %s | FileCheck %s %filecheck_options

// A function that is fully inlined into its callers is still recorded. Coverage
// answers whether a function's body ran transactionally, so a body that ran as
// part of a caller counts, even though nothing named after that function
// survives to run on its own.

// Every inlined callee has a flag of its own.
// CHECK-DAG: @"__RTFM.$covered.Caller" =
// CHECK-DAG: @"__RTFM.$covered._Z6HelperPi" =
// CHECK-DAG: @"__RTFM.$covered._ZL12StaticHelperPi" =
// CHECK-DAG: @"__RTFM.$covered._Z9TemplatedIiET_S0_" =

// The caller's closed variant marks its own flag and the three it absorbed, each
// displaced by the bias the runtime publishes.
// CHECK:     define {{.*}} @__RTFM.Caller(
// CHECK-DAG:   getelementptr i8, ptr @"__RTFM.$covered.Caller"
// CHECK-DAG:   getelementptr i8, ptr @"__RTFM.$covered._Z6HelperPi"
// CHECK-DAG:   getelementptr i8, ptr @"__RTFM.$covered._ZL12StaticHelperPi"
// CHECK-DAG:   getelementptr i8, ptr @"__RTFM.$covered._Z9TemplatedIiET_S0_"

__attribute__((always_inline)) inline void Helper(int* P)
{
	*P += 7;
}

static void StaticHelper(int* P)
{
	*P += 3;
}

template<typename T> T Templated(T V)
{
	return V * 2;
}

extern "C" void Caller(int* P)
{
	Helper(P);
	StaticHelper(P);
	*P = Templated<int>(*P);
}
