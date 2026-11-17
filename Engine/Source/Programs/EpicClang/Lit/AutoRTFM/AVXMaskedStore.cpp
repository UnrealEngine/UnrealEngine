// Copyright Epic Games, Inc. All Rights Reserved.

// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O0 -o - %s | FileCheck %s %filecheck_options --check-prefixes "CHECK,CHECK_O0"
// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O1 -o - %s | FileCheck %s %filecheck_options --check-prefixes "CHECK,CHECK_O3"
// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O2 -o - %s | FileCheck %s %filecheck_options
// RUN: clang++ -fautortfm -fno-exceptions %linux_x64_options -S -emit-llvm -O3 -o - %s | FileCheck %s %filecheck_options

#include <immintrin.h>

// CHECK-LABEL:  define dso_local void @__RTFM.DynamicMaskStore2xi64
// CHECK:        %[[MaskShr2xi64:[0-9a-zA-Z_.]+]] = lshr <2 x i64> %[[Mask2xi64:[0-9a-zA-Z_.]+]]
// CHECK:        %[[Mask2xi1:[0-9a-zA-Z_.]+]] = trunc <2 x i64> %[[MaskShr2xi64]] to <2 x i1>
// CHECK:        %[[Maski2:[0-9a-zA-Z_.]+]] = bitcast <2 x i1> %[[Mask2xi1]] to i2
// CHECK:        %[[Maski64:[0-9a-zA-Z_.]+]] = zext i2 %[[Maski2]] to i64
// CHECK:        call void @autortfm_record_masked_write(ptr readonly %{{[0-9a-zA-Z_.]+}}, i64 %[[Maski64]], i32 2, i32 8)
// CHECK:        call void @llvm.x86.avx2.maskstore.q(ptr %{{[0-9a-zA-Z_.]+}}, <2 x i64> %[[Mask2xi64]], <2 x i64> %{{[0-9a-zA-Z_.]+}})
// CHECK:        ret
__attribute__((__target__("avx2")))
extern "C" void DynamicMaskStore2xi64(long long* Vector, __m128i Mask, __m128d Value)
{
	_mm_maskstore_epi64(Vector, Mask, Value);
}

// CHECK-LABEL: define dso_local void @__RTFM.DynamicMaskStore2xf64
// CHECK:       @autortfm_record_masked_write
// CHECK:       ret
__attribute__((__target__("avx")))
extern "C" void DynamicMaskStore2xf64(double* Vector, __m128i Mask, __m128d Value)
{
	_mm_maskstore_pd(Vector, Mask, Value);
}

// CHECK-LABEL: define dso_local void @__RTFM.DynamicMaskStore4xi32
// CHECK:       @autortfm_record_masked_write
// CHECK:       ret
__attribute__((__target__("avx2")))
extern "C" void DynamicMaskStore4xi32(int* Vector, __m128i Mask, __m128d Value)
{
	_mm_maskstore_epi32(Vector, Mask, Value);
}

// CHECK-LABEL: define dso_local void @__RTFM.DynamicMaskStore4xf32
// CHECK:       @autortfm_record_masked_write
// CHECK:       ret
__attribute__((__target__("avx")))
extern "C" void DynamicMaskStore4xf32(float* Vector, __m128i Mask, __m128d Value)
{
	_mm_maskstore_ps(Vector, Mask, Value);
}

// CHECK-LABEL: define dso_local void @__RTFM.DynamicMaskStore4xi64
// CHECK:       @autortfm_record_masked_write
// CHECK:       ret
__attribute__((__target__("avx2")))
extern "C" void DynamicMaskStore4xi64(long long* Vector, __m256i Mask, __m256d Value)
{
	_mm256_maskstore_epi64(Vector, Mask, Value);
}

// CHECK-LABEL: define dso_local void @__RTFM.DynamicMaskStore4xf64
// CHECK:       @autortfm_record_masked_write
// CHECK:       ret
__attribute__((__target__("avx2")))
extern "C" void DynamicMaskStore4xf64(double* Vector, __m256i Mask, __m256d Value)
{
	_mm256_maskstore_pd(Vector, Mask, Value);
}

// CHECK-LABEL: define dso_local void @__RTFM.DynamicMaskStore8xi32
// CHECK:       @autortfm_record_masked_write
// CHECK:       ret
__attribute__((__target__("avx2")))
extern "C" void DynamicMaskStore8xi32(int* Vector, __m256i Mask, __m256d Value)
{
	_mm256_maskstore_epi32(Vector, Mask, Value);
}

// CHECK-LABEL: define dso_local void @__RTFM.DynamicMaskStore8xf32
// CHECK:       @autortfm_record_masked_write
// CHECK:       ret
__attribute__((__target__("avx2")))
extern "C" void DynamicMaskStore8xf32(float* Vector, __m256i Mask, __m256d Value)
{
	_mm256_maskstore_ps(Vector, Mask, Value);
}

// CHECK-LABEL: define dso_local void @__RTFM.ConstantMaskStore4xf32
// CHECK:       @autortfm_record_masked_write
// CHECK:       ret
__attribute__((__target__("avx")))
extern "C" void ConstantMaskStore4xf32(float* Vector, __m128d Value)
{
	__m128i Mask = _mm_setr_epi32(0ul, 0xFFFFFFFFul, 0xFFFFFFFFul, 0xFFFFFFFFul);
	_mm_maskstore_ps(Vector, Mask, Value);
}

// CHECK-LABEL: define dso_local void @__RTFM.ConstantMaskStore4xf64
// CHECK_O0:    %[[MaskShr4xi64:[0-9a-zA-Z_.]+]] = lshr <4 x i64> %[[Mask4xi64:[0-9a-zA-Z_.]+]],
// CHECK_O0:    %[[Mask4xi1:[0-9a-zA-Z_.]+]] = trunc <4 x i64> %[[MaskShr4xi64]] to <4 x i1>
// CHECK_O0:    %[[Maski4:[0-9a-zA-Z_.]+]] = bitcast <4 x i1> %[[Mask4xi1]] to i4
// CHECK_O0:    %[[Maski64:[0-9a-zA-Z_.]+]] = zext i4 %[[Maski4]] to i64
// CHECK_O0:    call void @autortfm_record_masked_write(ptr readonly %{{[0-9a-zA-Z_.]+}}, i64 %[[Maski64]], i32 4, i32 8)
// CHECK_O0:    call void @llvm.x86.avx.maskstore.pd.256(ptr %{{[0-9a-zA-Z_.]+}}, <4 x i64> %[[Mask4xi64]], <4 x double> %{{[0-9a-zA-Z_.]+}})

// CHECK_O3:    %[[Maski64:[0-9a-zA-Z_.]+]] = zext i4 bitcast (<4 x i1> <i1 false, i1 true, i1 true, i1 true> to i4) to i64
// CHECK_O3:    call void @autortfm_record_masked_write(ptr readonly %{{[0-9a-zA-Z_.]+}}, i64 %[[Maski64]], i32 4, i32 8)
// CHECK_O3:    call void @llvm.masked.store.v4f64.p0(<4 x double> %{{[0-9a-zA-Z_.]+}}, ptr{{( align 1)?}} %{{[0-9a-zA-Z_.]+}}, {{(i32 1, )?}}<4 x i1> <i1 false, i1 true, i1 true, i1 true>)
// CHECK:       ret
__attribute__((__target__("avx2")))
extern "C" void ConstantMaskStore4xf64(double* Vector, __m256d Value)
{
	__m256i Mask = _mm256_setr_epi64x(0ull, 0xFFFFFFFFFFFFFFFFull, 0xFFFFFFFFFFFFFFFFull, 0xFFFFFFFFFFFFFFFFull);
	_mm256_maskstore_pd(Vector, Mask, Value);
}
