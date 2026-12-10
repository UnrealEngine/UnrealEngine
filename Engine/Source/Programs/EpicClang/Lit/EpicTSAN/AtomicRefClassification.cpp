// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang-cl %windows_options /EHsc -fepictsan /c -Xclang -emit-llvm /O1 /Fo%t.ll %s
// RUN: FileCheck %s %filecheck_options --input-file=%t.ll

#include <atomic>

// Tests that the pass only treats a matched std::_Atomic_* call as std::atomic_ref
// when the first template argument really is a reference type.
//
// std::atomic_ref<T> reaches the same _Atomic_storage templates as std::atomic<T>
// but with T& as the first template argument, so `this` points at a pointer to T
// rather than at T. The pass loads through it to recover the real target address.
// Applying that load to a plain std::atomic passes the atomic's own contents to
// the runtime as the target address, so a hook still holding its null initial
// value is written through null.
//
// The classification walks the demangled first template argument looking for a
// trailing '&'. A function-pointer value type brings its own parameter list into
// that argument, and a reference parameter inside it used to end the walk early:
//   std::_Atomic_storage<void * (__cdecl *)(int &, int), 8>
// truncated to `void * (__cdecl *)(int &`.

extern "C" void* ValueParamFn(int, int);
extern "C" void* RefParamFn(int&, int);

extern "C" std::atomic<void* (*)(int, int)> ValueParamHook;
extern "C" std::atomic<void* (*)(int&, int)> RefParamHook;

extern "C" int GlobalTarget;

// A function-pointer atomic whose signature takes everything by value is stored
// through its own address.
// CHECK-LABEL: define {{.*}} @BindValueParamHook
// CHECK-NOT: @__Instrument_Load
// CHECK-NOT: load ptr, ptr @ValueParamHook
// CHECK: call void @__Instrument_AtomicStore_int64(ptr nonnull @ValueParamHook,
extern "C" void BindValueParamHook()
{
	ValueParamHook.store(&ValueParamFn, std::memory_order_release);
}

// A reference parameter in the signature must not change that: the store still
// targets the atomic itself and not the function pointer it currently holds.
// CHECK-LABEL: define {{.*}} @BindRefParamHook
// CHECK-NOT: @__Instrument_Load
// CHECK-NOT: load ptr, ptr @RefParamHook
// CHECK: call void @__Instrument_AtomicStore_int64(ptr nonnull @RefParamHook,
extern "C" void BindRefParamHook()
{
	RefParamHook.store(&RefParamFn, std::memory_order_release);
}

// A genuine std::atomic_ref still resolves to its referent rather than to the
// atomic_ref object.
// CHECK-LABEL: define {{.*}} @StoreThroughGlobalAtomicRef
// CHECK: call void @__Instrument_AtomicStore_int32(ptr nonnull @GlobalTarget,
extern "C" void StoreThroughGlobalAtomicRef(int Value)
{
	std::atomic_ref<int> Ref(GlobalTarget);
	Ref.store(Value, std::memory_order_release);
}
