// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O3 -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -S -emit-llvm -O3 -o - %s | FileCheck %s %filecheck_options

// A single barrier keeps the context-free variant.
// CHECK-LABEL: define dso_local void @__RTFM.OneWrite(
// CHECK-NOT:   call ptr @autortfm_get_context
// CHECK:       call void @autortfm_record_write_4(ptr
// CHECK:       ret void
extern "C" void OneWrite(int* X)
{
	*X = 1;
}

// Two barriers share one fetch.
// CHECK-LABEL: define dso_local void @__RTFM.TwoWrites(
// CHECK:       %[[CTX:[0-9a-zA-Z_.]+]] = call ptr @autortfm_get_context()
// CHECK:       call void @autortfm_record_write_4_ctx(ptr %[[CTX]], ptr
// CHECK:       call void @autortfm_record_write_8_ctx(ptr %[[CTX]], ptr
// CHECK-NOT:   call ptr @autortfm_get_context
// CHECK:       ret void
extern "C" void TwoWrites(int* X, long* Y)
{
	*X = 1;
	*Y = 2;
}

extern "C" void External();

// One fetch is shared across another call.
// CHECK-LABEL: define dso_local void @__RTFM.AcrossCall(
// CHECK:       %[[CTX:[0-9a-zA-Z_.]+]] = call ptr @autortfm_get_context()
// CHECK:       call void @autortfm_record_write_4_ctx(ptr %[[CTX]], ptr
// CHECK:       call void @autortfm_record_write_4_ctx(ptr %[[CTX]], ptr
// CHECK-NOT:   autortfm_get_context
// CHECK:       call void @autortfm_record_write_4_ctx(ptr %[[CTX]], ptr
// CHECK:       call void @autortfm_record_write_4_ctx(ptr %[[CTX]], ptr
// CHECK:       ret void
extern "C" void AcrossCall(int* X, int* Y, int* Z, int* W)
{
	*X = 1;
	*Y = 2;
	External();
	*Z = 3;
	*W = 4;
}

// A lone barrier in a loop is worth a fetch, which is placed outside the loop.
// CHECK-LABEL: define dso_local void @__RTFM.InLoop(
// CHECK:       %[[CTX:[0-9a-zA-Z_.]+]] = call ptr @autortfm_get_context()
// CHECK:       br label %[[LOOP:[0-9a-zA-Z_.]+]]
// CHECK:       {{^}}[[LOOP]]:
// CHECK-NOT:   autortfm_get_context
// CHECK:       call void @autortfm_record_write_4_ctx(ptr %[[CTX]], ptr
// CHECK-NOT:   autortfm_get_context
// CHECK:       br i1 {{.*}}label %[[LOOP]]
extern "C" void InLoop(int Count, int* X)
{
#pragma clang loop vectorize(disable)
#pragma nounroll
	for (int I = 0; I < Count; I++)
	{
		X[I * 2] = I;
	}
}
