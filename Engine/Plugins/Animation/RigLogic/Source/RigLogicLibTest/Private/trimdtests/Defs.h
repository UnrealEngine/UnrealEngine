// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "trimd/Macros.h"

#if defined(_MSC_VER) && !defined(__clang__) && _MSC_VER >= 1950 && defined(_M_FP_STRICT)
    #define TRIMD_TEST_FAST_SCALAR_UNFUSED 1
#endif

// gtest-specific, hence test-local rather than in trimd/Macros.h. Each test TU wraps its own body in
// TRIMD_IGNORE_GLOBAL_CONSTRUCTORS_PUSH/_POP: the TEST macros, not this header, define the globals.
#if defined(_MSC_VER) && defined(__clang__)
    #define TRIMD_IGNORE_GTEST_WARNINGS_PUSH                                                                                     \
        __pragma(warning(push)) __pragma(warning(disable : 4061 4121 4365 4987 4668 4996 6330)) _Pragma("clang diagnostic push") \
            _Pragma("clang diagnostic ignored \"-Wundef\"")
    #define TRIMD_IGNORE_GTEST_WARNINGS_POP _Pragma("clang diagnostic pop") __pragma(warning(pop))
#elif defined(_MSC_VER)
    #define TRIMD_IGNORE_GTEST_WARNINGS_PUSH                                                                                     \
        __pragma(warning(push)) __pragma(warning(disable : 4061 4121 4365 4987 4668 4996 6330))
    #define TRIMD_IGNORE_GTEST_WARNINGS_POP __pragma(warning(pop))
#elif defined(__clang__)
    #define TRIMD_IGNORE_GTEST_WARNINGS_PUSH _Pragma("clang diagnostic push") _Pragma("clang diagnostic ignored \"-Wundef\"")
    #define TRIMD_IGNORE_GTEST_WARNINGS_POP _Pragma("clang diagnostic pop")
#else
    #define TRIMD_IGNORE_GTEST_WARNINGS_PUSH
    #define TRIMD_IGNORE_GTEST_WARNINGS_POP
#endif

TRIMD_IGNORE_GTEST_WARNINGS_PUSH
#include <gtest/gtest.h>
TRIMD_IGNORE_GTEST_WARNINGS_POP

TRIMD_IGNORE_STDLIB_WARNINGS_PUSH
#include <cmath>
#include <cstdint>
#include <limits>
TRIMD_IGNORE_STDLIB_WARNINGS_POP

#ifndef INSTANTIATE_TEST_SUITE_P
    #define INSTANTIATE_TEST_SUITE_P INSTANTIATE_TEST_CASE_P
#endif

#ifndef TYPED_TEST_SUITE_P
    #define TYPED_TEST_SUITE_P TYPED_TEST_CASE_P
#endif

#ifndef REGISTER_TYPED_TEST_SUITE_P
    #define REGISTER_TYPED_TEST_SUITE_P REGISTER_TYPED_TEST_CASE_P
#endif

#ifndef INSTANTIATE_TYPED_TEST_SUITE_P
    #define INSTANTIATE_TYPED_TEST_SUITE_P INSTANTIATE_TYPED_TEST_CASE_P
#endif

#ifndef ASSERT_ELEMENTS_EQ
    #define ASSERT_ELEMENTS_EQ(result, expected, count)                                                                          \
        for (std::size_t i = 0ul; i < count; ++i) {                                                                              \
            ASSERT_EQ(result[i], expected[i]);                                                                                   \
        }
#endif

#ifndef EXPECT_ELEMENTS_EQ
    #define EXPECT_ELEMENTS_EQ(result, expected, count)                                                                          \
        for (std::size_t i = 0ul; i < count; ++i) {                                                                              \
            EXPECT_EQ(result[i], expected[i]);                                                                                   \
        }
#endif

#ifndef ASSERT_ELEMENTS_NEAR
    #define ASSERT_ELEMENTS_NEAR(result, expected, count, threshold)                                                             \
        for (std::size_t i = 0ul; i < count; ++i) {                                                                              \
            ASSERT_NEAR(result[i], expected[i], threshold);                                                                      \
        }
#endif

#ifndef EXPECT_ELEMENTS_NEAR
    #define EXPECT_ELEMENTS_NEAR(result, expected, count, threshold)                                                             \
        for (std::size_t i = 0ul; i < count; ++i) {                                                                              \
            EXPECT_NEAR(result[i], expected[i], threshold);                                                                      \
        }
#endif

// A function called through a volatile pointer is not inlined into its caller: a region kernel keeps its instructions
// where a compiler that folds intrinsics (GCC on NEON) would evaluate the constant operands at compile time, and an
// oracle's helpers stay functions of their own size where one body holding them all defeats VS2015's code generator.
template<typename Function>
Function opaque(Function function) {
    volatile Function pointer = function;
    return pointer;
}

// TRIMD_HAS_X87_FLOAT_MATH, where a test of what that build gives up (a result equal to the scalar reference's to the
// bit, a signalling NaN kept) skips. Not inline: behind a call the compiler does not fold the test's body stays
// reachable, so it compiles in every build. Defined in TestPlatform.cpp, not beside main: a consumer's merged runner
// brings its own.
bool x87FloatMath();

template<typename TVec>
inline bool near(const TVec& lhs, const TVec& rhs, float threshold) {
    float ls[TVec::size()];
    float rs[TVec::size()];
    lhs.unalignedStore(ls);
    rhs.unalignedStore(rs);
    for (std::size_t i = {}; i < lhs.size(); ++i) {
        if (std::abs(ls[i] - rs[i]) > threshold) {
            return false;
        }
    }
    return true;
}

// IEEE binary16 -> binary32 by hand: the oracle the SIMD half-float conversions are checked against.
inline float halfToFloat(std::uint16_t half) {
    const std::uint32_t exponent = (static_cast<std::uint32_t>(half) >> 10) & 0x1Fu;
    const std::uint32_t mantissa = half & 0x3FFu;
    float magnitude;
    if (exponent == 0u) {
        magnitude = std::ldexp(static_cast<float>(mantissa), -24);
    } else if (exponent == 0x1Fu) {
        magnitude = (mantissa == 0u) ? std::numeric_limits<float>::infinity() : std::numeric_limits<float>::quiet_NaN();
    } else {
        magnitude = std::ldexp(static_cast<float>(mantissa | 0x400u), static_cast<int>(exponent) - 25);
    }
    return ((half & 0x8000u) != 0u) ? -magnitude : magnitude;
}
