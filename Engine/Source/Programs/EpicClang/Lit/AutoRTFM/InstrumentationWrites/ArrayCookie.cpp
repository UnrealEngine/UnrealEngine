// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// RUN: clang++ -fautortfm -fno-exceptions -fsanitize=address -fsanitize-address-poison-custom-array-cookie %linux_x64_options -S -emit-llvm -O2 -o - %s | FileCheck %s %filecheck_options --implicit-check-not=autortfm_record_write_8
// RUN: clang++ -fautortfm -fno-exceptions -fsanitize=address -fsanitize-address-poison-custom-array-cookie %linux_aarch64_options -S -emit-llvm -O2 -o - %s | FileCheck %s %filecheck_options --implicit-check-not=autortfm_record_write_8

// Under AddressSanitizer the array cookie that new[] writes ahead of the
// elements is tagged as instrumentation and handed to the runtime to poison. A
// closed variant writes the cookie without recording it for rollback. For the
// replaceable global operator new[] that is because the block is fresh, like
// every other write into it. With -fsanitize-address-poison-custom-array-cookie
// the tag is also applied for a class-specific operator new[], whose block is
// not known to be fresh; there the tag alone keeps the cookie store unrecorded,
// while the zero-initialization of the elements in the same block is still
// recorded.

#include "AutoRTFM.h"

struct Element
{
	~Element();
	int Value = 0;
};

struct Pooled
{
	~Pooled();
	int Value = 0;
	static void* operator new[](unsigned long Size);
};

// CHECK-LABEL: define {{.*}}@__RTFM.NewArray(
// CHECK: store i64 %{{.*}}, ptr %{{.*}}, !nosanitize
// CHECK: __asan_poison_cxx_array_cookie
// CHECK: ret ptr
extern "C" Element* NewArray(unsigned long Count)
{
	return new Element[Count];
}

// The elements are recorded either as one range or one element at a time,
// which may share a context fetch.
// CHECK-LABEL: define {{.*}}@__RTFM.NewPooledArray(
// CHECK: store i64 %{{.*}}, ptr %{{.*}}, !nosanitize
// CHECK: __asan_poison_cxx_array_cookie
// CHECK: {{@autortfm_memset\(|@autortfm_record_write_4(_ctx)?\(}}
// CHECK: ret ptr
extern "C" Pooled* NewPooledArray(unsigned long Count)
{
	return new Pooled[Count];
}
