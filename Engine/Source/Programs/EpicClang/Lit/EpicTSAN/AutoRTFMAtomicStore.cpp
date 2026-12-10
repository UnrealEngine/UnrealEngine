// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang-cl %windows_options -fautortfm -fepictsan /c -Xclang -emit-llvm /Od /Fo%t_winOd.ll %s && FileCheck %s %filecheck_options --input-file=%t_winOd.ll
// RUN: clang-cl %windows_options -fautortfm -fepictsan /c -Xclang -emit-llvm /O1 /Fo%t_winO1.ll %s && FileCheck %s %filecheck_options --input-file=%t_winO1.ll
// RUN: clang-cl %windows_options -fautortfm -fepictsan /c -Xclang -emit-llvm /O2 /Fo%t_winO2.ll %s && FileCheck %s %filecheck_options --input-file=%t_winO2.ll

#include <atomic>

// An atomic store from closed code is recorded, so that aborting the
// transaction restores the previous value. This holds whether or not the store
// was replaced by an EpicTSAN instrumentation callback.

// CHECK-LABEL: define {{.*}} @__RTFM.AtomicStore8(
// CHECK: @autortfm_record_write
// CHECK: @__Instrument_AtomicStore_int8(
extern "C" void AtomicStore8(std::atomic<char>* P, char V)
{
	P->store(V, std::memory_order_relaxed);
}

// CHECK-LABEL: define {{.*}} @__RTFM.AtomicStore16(
// CHECK: @autortfm_record_write
// CHECK: @__Instrument_AtomicStore_int16(
extern "C" void AtomicStore16(std::atomic<short>* P, short V)
{
	P->store(V, std::memory_order_relaxed);
}

// CHECK-LABEL: define {{.*}} @__RTFM.AtomicStore32(
// CHECK: @autortfm_record_write
// CHECK: @__Instrument_AtomicStore_int32(
extern "C" void AtomicStore32(std::atomic<int>* P, int V)
{
	P->store(V, std::memory_order_release);
}

// CHECK-LABEL: define {{.*}} @__RTFM.AtomicStore64(
// CHECK: @autortfm_record_write
// CHECK: @__Instrument_AtomicStore_int64(
extern "C" void AtomicStore64(std::atomic<long long>* P, long long V)
{
	P->store(V, std::memory_order_seq_cst);
}

// An atomic load writes nothing, so it records nothing.
// CHECK-LABEL: define {{.*}} @__RTFM.AtomicLoad32(
// CHECK-NOT: @autortfm_record_write
// CHECK: ret
extern "C" int AtomicLoad32(std::atomic<int>* P)
{
	return P->load(std::memory_order_acquire);
}
