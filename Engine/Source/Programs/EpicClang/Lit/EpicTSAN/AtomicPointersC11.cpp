// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang-cl %windows_options /TC /std:c11 -fautortfm -fepictsan /c -Xclang -emit-llvm /O1 /Fo%t.ll %s
// RUN: FileCheck %s %filecheck_options --input-file=%t.ll --implicit-check-not="load ptr, ptr null" --implicit-check-not="load i64, ptr null"

// C11 atomic compare-exchange on a pointer with a null expected value passes a
// writable expected slot to the compare-exchange instrumentation callback.

#include <stdatomic.h>

// CHECK-LABEL: define {{.*}} @ComparePointerC11(
// CHECK: [[Expected:%[^ ]+]] = alloca {{ptr|i64}}
// CHECK: store {{ptr null|i64 0}}, ptr [[Expected]],
// CHECK: call i64 @__Instrument_AtomicCompareExchange_int64(ptr {{[^,]+}}, ptr [[Expected]], i64
// CHECK: ret i1
_Bool ComparePointerC11(_Atomic(void*)* Address, void* Desired)
{
	void* Expected = 0;
	return atomic_compare_exchange_strong(Address, &Expected, Desired);
}
