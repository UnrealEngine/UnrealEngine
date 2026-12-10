// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ -fno-exceptions -fautortfm -Xclang -mllvm -Xclang -autortfm-coverage %linux_x64_options -S -emit-llvm -O2 -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fno-exceptions -fautortfm -Xclang -mllvm -Xclang -autortfm-coverage %linux_aarch64_options -S -emit-llvm -O2 -o - %s | FileCheck %s %filecheck_options

// A body inlined into a closed variant is recorded only where it runs in closed
// context. A body inlined into a region of the closed variant that runs open,
// such as a static-local initializer or the inlined body of an open or internal
// function, does not mark its flag, while a body inlined outside such a region
// still does. The open variant of a function marks nothing.

#include "AutoRTFM.h"

extern "C" int Next();

// Inlined outside any open region, so each closed caller below marks it.
__attribute__((always_inline)) inline void ClosedHelper(int* P)
{
	*P += Next();
}

struct Widget
{
	__attribute__((always_inline)) Widget() : Value(Next()) {}
	int Value;
};

// The constructor is inlined into the static-local initializer, which runs open,
// so only the caller and the helper inlined ahead of it are marked.
// CHECK-LABEL: define {{.*}} @StaticLocal(
// CHECK-NOT:     $covered.
// CHECK:       {{^}}}
// CHECK-LABEL: define {{.*}} @__RTFM.StaticLocal(
// CHECK-DAG:     getelementptr i8, ptr @"__RTFM.$covered.StaticLocal"
// CHECK-DAG:     getelementptr i8, ptr @"__RTFM.$covered._Z12ClosedHelperPi"
// CHECK-NOT:     $covered.
// CHECK:         call void @autortfm_pre_static_local_initializer()
// CHECK-NOT:     $covered.
// CHECK:         call void @autortfm_post_static_local_initializer()
// CHECK-NOT:     $covered.
// CHECK:       {{^}}}
extern "C" int StaticLocal(int* P)
{
	ClosedHelper(P);
	static Widget W;
	return W.Value;
}

__attribute__((always_inline)) inline void OpenedHelper(int* P)
{
	*P += Next();
}

// Inlined both into the open region and after it.
__attribute__((always_inline)) inline void SharedHelper(int* P)
{
	*P += Next();
}

AUTORTFM_OPEN __attribute__((always_inline)) inline void Opened(int* P)
{
	OpenedHelper(P);
	SharedHelper(P);
}

// Both helpers are inlined into the body of an open function, which is in turn
// inlined into the closed caller, and the region ends where the transaction
// resumes. Neither helper is marked from inside the region, and the shared
// helper is marked exactly once, from its closed call after the region.
// CHECK-LABEL: define {{.*}} @CallsOpen(
// CHECK-NOT:     $covered.
// CHECK:       {{^}}}
// CHECK-LABEL: define {{.*}} @__RTFM.CallsOpen(
// CHECK:         getelementptr i8, ptr @"__RTFM.$covered.CallsOpen"
// CHECK-NOT:     $covered.
// CHECK:         call void @autortfm_maybe_throw()
// CHECK-NOT:     $covered.
// CHECK:         getelementptr i8, ptr @"__RTFM.$covered._Z12SharedHelperPi"
// CHECK-NOT:     $covered.
// CHECK:       {{^}}}
extern "C" void CallsOpen(int* P)
{
	Opened(P);
	SharedHelper(P);
}

__attribute__((always_inline)) inline void LambdaHelper(int* P)
{
	*P += Next();
}

// The helper is inlined into the body of an open lambda, which is in turn
// inlined into the closed caller.
// CHECK-LABEL: define {{.*}} @CallsOpenLambda(
// CHECK-NOT:     $covered.
// CHECK:       {{^}}}
// CHECK-LABEL: define {{.*}} @__RTFM.CallsOpenLambda(
// CHECK-DAG:     getelementptr i8, ptr @"__RTFM.$covered.CallsOpenLambda"
// CHECK-DAG:     getelementptr i8, ptr @"__RTFM.$covered._Z12ClosedHelperPi"
// CHECK-NOT:     $covered.
// CHECK:         call void @autortfm_maybe_throw()
// CHECK-NOT:     $covered.
// CHECK:       {{^}}}
extern "C" void CallsOpenLambda(int* P)
{
	ClosedHelper(P);
	[P] AUTORTFM_OPEN { LambdaHelper(P); }();
}

__attribute__((always_inline)) inline void InternalHelper(int* P)
{
	*P += Next();
}

// Internal mode has no AUTORTFM_ macro of its own, so spell the attribute
// directly.
[[clang::autortfm(autortfm_mode_internal)]] __attribute__((always_inline)) inline void Internal(int* P)
{
	InternalHelper(P);
}

// The helper is inlined into the body of an internal function, which is in turn
// inlined into the closed caller. The inlined internal body calls Next directly
// rather than through its closed variant.
// CHECK-LABEL: define {{.*}} @CallsInternal(
// CHECK-NOT:     $covered.
// CHECK:       {{^}}}
// CHECK-LABEL: define {{.*}} @__RTFM.CallsInternal(
// CHECK-DAG:     getelementptr i8, ptr @"__RTFM.$covered.CallsInternal"
// CHECK-DAG:     getelementptr i8, ptr @"__RTFM.$covered._Z12ClosedHelperPi"
// CHECK-NOT:     $covered.
// CHECK:         call i32 @Next()
// CHECK-NOT:     $covered.
// CHECK:       {{^}}}
extern "C" void CallsInternal(int* P)
{
	ClosedHelper(P);
	Internal(P);
}

__attribute__((always_inline)) inline void NestedHelper(int* P)
{
	*P += Next();
}

AUTORTFM_OPEN __attribute__((always_inline)) inline void OpenedNested(int* P)
{
	NestedHelper(P);
}

struct Gadget
{
	__attribute__((always_inline)) Gadget() { OpenedNested(&Value); }
	int Value = 0;
};

// The constructor is inlined into the static-local initializer, and an open
// function is inlined into the constructor, so the helper sits in an open region
// nested inside another. Neither the constructor nor the helper is marked.
// CHECK-LABEL: define {{.*}} @NestedStaticLocal(
// CHECK-NOT:     $covered.
// CHECK:       {{^}}}
// CHECK-LABEL: define {{.*}} @__RTFM.NestedStaticLocal(
// CHECK-DAG:     getelementptr i8, ptr @"__RTFM.$covered.NestedStaticLocal"
// CHECK-DAG:     getelementptr i8, ptr @"__RTFM.$covered._Z12ClosedHelperPi"
// CHECK-NOT:     $covered.
// CHECK:         call void @autortfm_pre_static_local_initializer()
// CHECK-NOT:     $covered.
// CHECK:         call void @autortfm_post_static_local_initializer()
// CHECK-NOT:     $covered.
// CHECK:       {{^}}}
extern "C" int NestedStaticLocal(int* P)
{
	ClosedHelper(P);
	static Gadget G;
	return G.Value;
}
