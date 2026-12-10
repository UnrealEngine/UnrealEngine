// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O2 -o - %s | FileCheck %s %filecheck_options

// A destructor's store is recorded before an open placement constructor reuses
// the same storage.

#include "AutoRTFM.h"

struct Cell
{
	AUTORTFM_OPEN __attribute__((noinline)) Cell() : Value(0) {}
	~Cell() { Value = 1; }
	int Value;
};

// CHECK-LABEL: define dso_local void @__RTFM.Reconstruct(
// CHECK: call void @autortfm_record_write_4(ptr {{[^%]*}}%[[PTR:[^ )]+]])
// CHECK: store i32 1, ptr %[[PTR]]
// CHECK: call void @_ZN4CellC2Ev(ptr {{.*}}%[[PTR]])
// CHECK: call void @autortfm_maybe_throw()
// CHECK: ret void
extern "C" void Reconstruct(Cell* Object)
{
	Object->~Cell();
	new (Object) Cell;
}
