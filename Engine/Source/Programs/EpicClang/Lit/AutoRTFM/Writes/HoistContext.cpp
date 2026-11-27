// Copyright Epic Games, Inc. All Rights Reserved.

// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O3 -mllvm -autortfm-hoist-context=function -o - %s | FileCheck %s --check-prefixes=CHECK,FUNC %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O3 -mllvm -autortfm-hoist-context=run -o - %s | FileCheck %s --check-prefixes=CHECK,REGION %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O3 -o - %s | FileCheck %s --check-prefixes=CHECK,FUNC %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O3 -mllvm -autortfm-hoist-context=none -o - %s | FileCheck %s --check-prefix=NONE %filecheck_options

// NONE-NOT: autortfm_get_context
// NONE-NOT: _ctx(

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

// Function mode shares one fetch across the call; run mode refetches after it.
// CHECK-LABEL: define dso_local void @__RTFM.AcrossCall(
// CHECK:       %[[CTX0:[0-9a-zA-Z_.]+]] = call ptr @autortfm_get_context()
// CHECK:       call void @autortfm_record_write_4_ctx(ptr %[[CTX0]], ptr
// CHECK:       call void @autortfm_record_write_4_ctx(ptr %[[CTX0]], ptr
// FUNC-NOT:    autortfm_get_context
// REGION:      %[[CTX1:[0-9a-zA-Z_.]+]] = {{.*}}call ptr @autortfm_get_context()
// FUNC:        call void @autortfm_record_write_4_ctx(ptr %[[CTX0]], ptr
// REGION:      call void @autortfm_record_write_4_ctx(ptr %[[CTX1]], ptr
// FUNC:        call void @autortfm_record_write_4_ctx(ptr %[[CTX0]], ptr
// REGION:      call void @autortfm_record_write_4_ctx(ptr %[[CTX1]], ptr
// CHECK:       ret void
extern "C" void AcrossCall(int* X, int* Y, int* Z, int* W)
{
	*X = 1;
	*Y = 2;
	External();
	*Z = 3;
	*W = 4;
}

// In function mode a lone barrier in a loop is worth a fetch, which is placed
// outside the loop.
// FUNC-LABEL: define dso_local void @__RTFM.InLoop(
// FUNC:       %[[CTX:[0-9a-zA-Z_.]+]] = call ptr @autortfm_get_context()
// FUNC:       br label
// FUNC:       call void @autortfm_record_write_4_ctx(ptr %[[CTX]], ptr
// FUNC-NOT:   call ptr @autortfm_get_context
// FUNC:       ret void
extern "C" void InLoop(int Count, int* X)
{
#pragma clang loop vectorize(disable)
#pragma nounroll
	for (int I = 0; I < Count; I++)
	{
		X[I * 2] = I;
	}
}
