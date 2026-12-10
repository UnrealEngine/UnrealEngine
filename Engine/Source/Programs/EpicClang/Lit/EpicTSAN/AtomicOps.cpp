// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ -fepictsan -fno-exceptions %linux_x64_options -S -emit-llvm -O1 -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fepictsan -fno-exceptions %linux_aarch64_options -S -emit-llvm -O1 -o - %s | FileCheck %s %filecheck_options

#include <atomic>

// Verify that atomic loads are instrumented.
// CHECK-LABEL: define {{.*}} @AtomicLoad
// CHECK: call {{.*}} @__Instrument_AtomicLoad_int32(
// CHECK: ret
extern "C" int AtomicLoad(std::atomic<int>* P)
{
	return P->load(std::memory_order_acquire);
}

// Verify that atomic stores are instrumented.
// CHECK-LABEL: define {{.*}} @AtomicStore
// CHECK: call {{.*}} @__Instrument_AtomicStore_int32(
// CHECK: ret
extern "C" void AtomicStore(std::atomic<int>* P, int V)
{
	P->store(V, std::memory_order_release);
}

// Verify that atomic exchange is instrumented.
// CHECK-LABEL: define {{.*}} @AtomicExchange
// CHECK: call {{.*}} @__Instrument_AtomicExchange_int32(
// CHECK: ret
extern "C" int AtomicExchange(std::atomic<int>* P, int V)
{
	return P->exchange(V, std::memory_order_acq_rel);
}

// Verify that atomic fetch_add is instrumented.
// CHECK-LABEL: define {{.*}} @AtomicFetchAdd
// CHECK: call {{.*}} @__Instrument_AtomicFetchAdd_int32(
// CHECK: ret
extern "C" int AtomicFetchAdd(std::atomic<int>* P, int V)
{
	return P->fetch_add(V, std::memory_order_relaxed);
}
