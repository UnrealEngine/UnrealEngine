// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "trimdtests/Defs.h"

#include "trimd/TRiMD.h"

TRIMD_IGNORE_STDLIB_WARNINGS_PUSH
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <vector>
TRIMD_IGNORE_STDLIB_WARNINGS_POP

// Shared by the differential tests: every float vector type of the build (the one-lane forms included), a seeded value
// stream with the IEEE special values in front, and element-wise load / store of a vector from / to a value list.
namespace lanes {

using FloatTypes = ::testing::Types<trimd::scalar::F32,
                                    trimd::scalar::F128,
                                    trimd::scalar::F256,
                                    trimd::fallback::T512<trimd::scalar::F256>
#ifdef TRIMD_ENABLE_SSE
                                    ,
                                    trimd::sse::TF128<trimd::FPModel::Precise, 1>,
                                    trimd::sse::F128,
                                    trimd::sse::F256,
                                    trimd::fallback::T512<trimd::sse::F256>
#endif  // TRIMD_ENABLE_SSE
#ifdef TRIMD_ENABLE_AVX
                                    ,
                                    trimd::avx::F256,
                                    trimd::fallback::T512<trimd::avx::F256>
#endif  // TRIMD_ENABLE_AVX
#ifdef TRIMD_ENABLE_AVX512
                                    ,
                                    trimd::avx512::F512
#endif  // TRIMD_ENABLE_AVX512
#ifdef TRIMD_ENABLE_NEON
                                    ,
                                    trimd::neon::TF128<trimd::FPModel::Precise, 1>,
                                    trimd::neon::F128,
                                    trimd::neon::F256,
                                    trimd::fallback::T512<trimd::neon::F256>
#endif  // TRIMD_ENABLE_NEON
                                    >;

// Every double vector type of the build.
using DoubleTypes = ::testing::Types<trimd::scalar::D128,
                                     trimd::scalar::D256,
                                     trimd::scalar::D512,
                                     trimd::scalar::D128Fast
#ifdef TRIMD_ENABLE_SSE
                                     ,
                                     trimd::sse::D128,
                                     trimd::sse::D256,
                                     trimd::sse::D512
#endif  // TRIMD_ENABLE_SSE
#ifdef TRIMD_ENABLE_AVX
                                     ,
                                     trimd::avx::D256,
                                     trimd::avx::D512
#endif  // TRIMD_ENABLE_AVX
#ifdef TRIMD_ENABLE_AVX512
                                     ,
                                     trimd::avx512::D512
#endif  // TRIMD_ENABLE_AVX512
#if defined(TRIMD_ENABLE_NEON) && defined(TRIMD_PLATFORM_ARM64)
                                     ,
                                     trimd::neon::D128,
                                     trimd::neon::D256,
                                     trimd::neon::D512
#endif  // TRIMD_ENABLE_NEON && TRIMD_PLATFORM_ARM64
                                     >;

// Every integer vector type of the build.
using IntegerTypes = ::testing::Types<trimd::scalar::I128,
                                      trimd::scalar::I256,
                                      trimd::scalar::I512,
                                      trimd::scalar::I128Fast
#ifdef TRIMD_ENABLE_SSE
                                      ,
                                      trimd::sse::I128,
                                      trimd::sse::I256,
                                      trimd::sse::I512
#endif  // TRIMD_ENABLE_SSE
#if defined(TRIMD_ENABLE_AVX) && defined(TRIMD_HAS_AVX2)
                                      ,
                                      trimd::avx::I256,
                                      trimd::avx::I512
#endif  // TRIMD_ENABLE_AVX && TRIMD_HAS_AVX2
#ifdef TRIMD_ENABLE_AVX512
                                      ,
                                      trimd::avx512::I512
#endif  // TRIMD_ENABLE_AVX512
#ifdef TRIMD_ENABLE_NEON
                                      ,
                                      trimd::neon::I128,
                                      trimd::neon::I256,
                                      trimd::neon::I512
#endif  // TRIMD_ENABLE_NEON
                                      >;

// The float vectors and the same-width integer vector they convert to, the SSE and NEON modules' one-lane forms included.
template<typename TFloat, typename TInt>
struct Convertible {
    using Float = TFloat;
    using Int = TInt;
};

using ConvertibleTypes = ::testing::Types<
    Convertible<trimd::scalar::F32, trimd::scalar::T32<std::int32_t>>,
    Convertible<trimd::scalar::F128, trimd::scalar::I128>,
    Convertible<trimd::scalar::F128Fast, trimd::scalar::I128Fast>,
    Convertible<trimd::scalar::F256, trimd::scalar::I256>,
    Convertible<trimd::fallback::T512<trimd::scalar::F256>, trimd::scalar::I512>
#ifdef TRIMD_ENABLE_SSE
    ,
    Convertible<trimd::sse::TF128<trimd::FPModel::Precise, 1>, trimd::scalar::T32<std::int32_t, trimd::FPModel::Precise>>,
    Convertible<trimd::sse::TF128<trimd::FPModel::Fast, 1>, trimd::scalar::T32<std::int32_t, trimd::FPModel::Fast>>,
    Convertible<trimd::sse::F128, trimd::sse::I128>,
    Convertible<trimd::sse::F256, trimd::sse::I256>,
    Convertible<trimd::fallback::T512<trimd::sse::F256>, trimd::sse::I512>
#endif  // TRIMD_ENABLE_SSE
#ifdef TRIMD_ENABLE_AVX
    ,
    Convertible<trimd::avx::F256, trimd::sse::I256>,
    Convertible<trimd::fallback::T512<trimd::avx::F256>, trimd::sse::I512>
#endif  // TRIMD_ENABLE_AVX
#if defined(TRIMD_ENABLE_AVX) && defined(TRIMD_HAS_AVX2)
    ,
    Convertible<trimd::avx::F256, trimd::avx::I256>,
    Convertible<trimd::fallback::T512<trimd::avx::F256>, trimd::avx::I512>
#endif  // TRIMD_ENABLE_AVX && TRIMD_HAS_AVX2
#ifdef TRIMD_ENABLE_AVX512
    ,
    Convertible<trimd::avx512::F512, trimd::avx512::I512>
#endif  // TRIMD_ENABLE_AVX512
#ifdef TRIMD_ENABLE_NEON
    ,
    Convertible<trimd::neon::TF128<trimd::FPModel::Precise, 1>, trimd::scalar::T32<std::int32_t, trimd::FPModel::Precise>>,
    Convertible<trimd::neon::TF128<trimd::FPModel::Fast, 1>, trimd::scalar::T32<std::int32_t, trimd::FPModel::Fast>>,
    Convertible<trimd::neon::F128, trimd::neon::I128>,
    Convertible<trimd::neon::F256, trimd::neon::I256>,
    Convertible<trimd::fallback::T512<trimd::neon::F256>, trimd::neon::I512>
#endif  // TRIMD_ENABLE_NEON
    >;

struct SplitMix32 {
    std::uint32_t state;

    std::uint32_t next() {
        state += 0x9E3779B9u;
        std::uint32_t z = state;
        z = (z ^ (z >> 16u)) * 0x85EBCA6Bu;
        z = (z ^ (z >> 13u)) * 0xC2B2AE35u;
        return z ^ (z >> 16u);
    }
};

// A value of random bits, every exponent, subnormals and NaNs included (overloaded on the type: a constant condition
// would trip MSVC's C4127).
inline float randomBits(SplitMix32& random, float) {
    const std::uint32_t bits = random.next();
    float value;
    std::memcpy(&value, &bits, sizeof(value));
    return value;
}

inline double randomBits(SplitMix32& random, double) {
    // Two draws, sequenced: the first is the high half (an operand order the | expression would leave unspecified).
    const std::uint64_t high = random.next();
    const std::uint64_t low = random.next();
    const std::uint64_t bits = (high << 32u) | low;
    double value;
    std::memcpy(&value, &bits, sizeof(value));
    return value;
}

template<typename T>
inline bool sameBits(T a, T b) {
    return std::memcmp(&a, &b, sizeof(T)) == 0;
}

// Equal bits, or NaN on both sides (the NaN payload and sign are not part of any contract here).
template<typename T>
inline bool sameValue(T a, T b) {
    return sameBits(a, b) || (std::isnan(a) && std::isnan(b));
}

// The specials, then `count` values with random bits (every exponent, subnormals and NaNs included), then `count`
// moderate values whose products and sums stay finite.
template<typename T>
inline std::vector<T> values(std::size_t count, std::uint32_t seed) {
    const T inf = std::numeric_limits<T>::infinity();
    const T nan = std::numeric_limits<T>::quiet_NaN();
    const T tiny = std::numeric_limits<T>::denorm_min();
    const T least = std::numeric_limits<T>::min();
    const T most = std::numeric_limits<T>::max();
    std::vector<T> result{T(0), -T(0), T(1), -T(1), inf, -inf, nan, tiny, -tiny, least, -least, most, -most, T(0.5), T(3)};
    SplitMix32 random{seed};
    for (std::size_t i = 0ul; i < count; ++i) {
        result.push_back(randomBits(random, T{}));
    }
    for (std::size_t i = 0ul; i < count; ++i) {
        const T unit = static_cast<T>(random.next() >> 8u) / T(16777216) * T(2) - T(1);
        result.push_back(unit * T(1000));
    }
    return result;
}

// The two's complement edge values, then `count` values of random bits.
inline std::vector<std::int32_t> integers(std::size_t count, std::uint32_t seed) {
    std::vector<std::int32_t> result{0, 1, -1, 2, -2, 2147483647, -2147483647 - 1, 65536, -65536};
    SplitMix32 random{seed};
    for (std::size_t i = 0ul; i < count; ++i) {
        result.push_back(trimd::bitcast<std::int32_t>(random.next()));
    }
    return result;
}

template<typename TVec, typename T>
inline TVec load(const std::vector<T>& from, std::size_t first) {
    alignas(TVec::alignment()) T elements[TVec::size()];
    for (std::size_t i = 0ul; i < TVec::size(); ++i) {
        elements[i] = from[(first + i) % from.size()];
    }
    return TVec::fromAlignedSource(elements);
}

template<typename TVec, typename T>
inline void store(const TVec& v, T* out) {
    alignas(TVec::alignment()) T elements[TVec::size()];
    v.alignedStore(elements);
    std::memcpy(out, elements, sizeof(elements));
}

}  // namespace lanes
