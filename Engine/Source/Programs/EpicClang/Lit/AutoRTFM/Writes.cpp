// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O3 -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions %linux_aarch64_options -S -emit-llvm -O3 -o - %s | FileCheck %s %filecheck_options

#include "AutoRTFM.h"

#include <cstring>

using float4 = float __attribute__((ext_vector_type(4)));
using float8 = float __attribute__((ext_vector_type(8)));

// CHECK: define dso_local void @__RTFM.TestBitWidth8
// CHECK: void @autortfm_record_write
// CHECK: store i8
extern "C" void TestBitWidth8(char& X)
{
	X = 42;
}

// CHECK: define dso_local void @__RTFM.TestBitWidth16
// CHECK: void @autortfm_record_write
// CHECK: store i16
extern "C" void TestBitWidth16(short& X)
{
	X = 42;
}

// CHECK: define dso_local void @__RTFM.TestBitWidth32
// CHECK: void @autortfm_record_write
// CHECK: store i32
extern "C" void TestBitWidth32(int& X)
{
	X = 42;
}

// CHECK: define dso_local void @__RTFM.TestBitWidth64
// CHECK: void @autortfm_record_write_8
// CHECK: store double
extern "C" void TestBitWidth64(double& X)
{
	X = 42;
}

// CHECK: define dso_local void @__RTFM.TestBitWidth128
// CHECK: void @autortfm_record_write
// CHECK: store <4 x float>
extern "C" void TestBitWidth128(float4& X)
{
	X = 42;
}

// CHECK: define dso_local void @__RTFM.TestBitWidth16Unaligned
// CHECK: void @autortfm_record_write
// CHECK: store i16
extern "C" void TestBitWidth16Unaligned(void* X)
{
	short Y = 42;
	memcpy(X, &Y, sizeof(Y));
}

// CHECK: define dso_local void @__RTFM.TestBitWidth32Unaligned
// CHECK: void @autortfm_record_write
// CHECK: store i32
extern "C" void TestBitWidth32Unaligned(void* X)
{
	int Y = 42;
	memcpy(X, &Y, sizeof(Y));
}

// CHECK: define dso_local void @__RTFM.TestBitWidth64Unaligned
// CHECK: void @autortfm_record_write_8
// CHECK: store double
extern "C" void TestBitWidth64Unaligned(void* X)
{
	double Y = 42;
	memcpy(X, &Y, sizeof(Y));
}

// CHECK: define dso_local void @__RTFM.TestBitWidth128Unaligned
// CHECK: void @autortfm_record_write
// CHECK: store <4 x float>
extern "C" void TestBitWidth128Unaligned(void* X)
{
	float4 Y = 42;
	memcpy(X, &Y, sizeof(Y));
}

// CHECK: define dso_local void @__RTFM.TestBitWidth8OverAligned
// CHECK: void @autortfm_record_write
// CHECK: store i8
extern "C" void TestBitWidth8OverAligned(float4* X)
{
	char Y = 42;
	memcpy(X, &Y, sizeof(Y));
}

// CHECK: define dso_local void @__RTFM.TestBitWidth16OverAligned
// CHECK: void @autortfm_record_write
// CHECK: store i16
extern "C" void TestBitWidth16OverAligned(float4* X)
{
	short Y = 42;
	memcpy(X, &Y, sizeof(Y));
}

// CHECK: define dso_local void @__RTFM.TestBitWidth32OverAligned
// CHECK: void @autortfm_record_write
// CHECK: store i32
extern "C" void TestBitWidth32OverAligned(float4* X)
{
	int Y = 42;
	memcpy(X, &Y, sizeof(Y));
}

// CHECK: define dso_local void @__RTFM.TestBitWidth64OverAligned
// CHECK: void @autortfm_record_write_8
// CHECK: store double
extern "C" void TestBitWidth64OverAligned(float4* X)
{
	double Y = 42;
	memcpy(X, &Y, sizeof(Y));
}

// CHECK: define dso_local void @__RTFM.TestBitWidth128OverAligned
// CHECK: void @autortfm_record_write
// CHECK: store <4 x float>
extern "C" void TestBitWidth128OverAligned(float8* X)
{
	float4 Y = 42;
	memcpy(X, &Y, sizeof(Y));
}
