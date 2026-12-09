// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "trimd/FPModel.h"
#include "trimd/Fallback.h"
#include "trimd/Macros.h"
#include "trimd/Platform.h"
#include "trimd/Utils.h"

TRIMD_IGNORE_STDLIB_WARNINGS_PUSH
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <type_traits>
TRIMD_IGNORE_STDLIB_WARNINGS_POP

namespace trimd {

namespace impl {

// An integer lane's difference, negation and absolute value wrap around as impl::add does, so abs(INT32_MIN) is
// INT32_MIN as pabsd and vabsq_s32 give. A float lane's difference is its own -, spelled at the vectors.
template<typename T>
FORCE_INLINE T subtract(T lhs, T rhs) {
    using Bits = typename std::make_unsigned<T>::type;
    return bitcast<T>(bitcast<Bits>(lhs) - bitcast<Bits>(rhs));
}

// IEEE negate flips the sign bit, a NaN's too, as the vectors' xor does; `-x` is that only where the compiler emits
// fneg (Clang 7 and 8 at -O0 subtract from -0.0, which keeps a NaN's sign). An integer negates with the wrap-around of
// `subtract`.
template<typename T>
FORCE_INLINE T TRIMD_VECTORCALL negate(T value, std::true_type) {
    using Bits = typename std::conditional<sizeof(T) == sizeof(std::uint64_t), std::uint64_t, std::uint32_t>::type;
    const Bits signBit = Bits{1} << (sizeof(T) * 8u - 1u);
    return bitcast<T>(bitcast<Bits>(value) ^ signBit);
}

template<typename T>
FORCE_INLINE T negate(T value, std::false_type) {
    return subtract(T{}, value);
}

template<typename T>
FORCE_INLINE T abs(T value, std::false_type) {
    return value < T{} ? negate(value, std::false_type{}) : value;
}

// A float lane's magnitude and sign transfer change the sign bit alone, a signalling NaN's too, as the vectors' andnot
// and or do, so both are written on the lane's bits: std::abs and std::copysign are that only where the compiler
// expands them, and cl calls its runtime where it does not, which quiets one (32-bit x86: every form unoptimized and
// copysign optimized too; x64: the float abs unoptimized).
template<typename T>
FORCE_INLINE T TRIMD_VECTORCALL abs(T value, std::true_type) {
    using Bits = typename std::conditional<sizeof(T) == sizeof(std::uint64_t), std::uint64_t, std::uint32_t>::type;
    const Bits signBit = Bits{1} << (sizeof(T) * 8u - 1u);
    return bitcast<T>(bitcast<Bits>(value) & ~signBit);
}

template<typename T>
FORCE_INLINE T TRIMD_VECTORCALL copysign(T magnitude, T sign) {
    using Bits = typename std::conditional<sizeof(T) == sizeof(std::uint64_t), std::uint64_t, std::uint32_t>::type;
    const Bits signBit = Bits{1} << (sizeof(T) * 8u - 1u);
    return bitcast<T>((bitcast<Bits>(magnitude) & ~signBit) | (bitcast<Bits>(sign) & signBit));
}

}  // namespace impl

namespace scalar {

template<typename T, FPModel Mode = FPModel::Precise, typename Meta = void>
struct T128 {
    using value_type = typename std::remove_cv<T>::type;
    using meta = Meta;

    static_assert(sizeof(value_type) == 4, "Only 32-bit types are supported");

    std::array<value_type, 4> data;

    FORCE_INLINE T128() :
        data{} {
    }

    FORCE_INLINE T128(value_type v1, value_type v2, value_type v3, value_type v4) :
        data({v1, v2, v3, v4}) {
    }

    explicit FORCE_INLINE T128(value_type value) :
        T128(value, value, value, value) {
    }

    static FORCE_INLINE T128 fromAlignedSource(const value_type* source) {
        return T128{source[0], source[1], source[2], source[3]};
    }

    static FORCE_INLINE T128 fromUnalignedSource(const value_type* source) {
        return T128::fromAlignedSource(source);
    }

    static FORCE_INLINE T128 loadSingleValue(const value_type* source) {
        return T128{source[0], value_type{}, value_type{}, value_type{}};
    }

    template<typename U>
    static FORCE_INLINE void prefetchT0(const U* /*unused*/) {
        // Intentionally noop
    }

    template<typename U>
    static FORCE_INLINE void prefetchT1(const U* /*unused*/) {
        // Intentionally noop
    }

    template<typename U>
    static FORCE_INLINE void prefetchT2(const U* /*unused*/) {
        // Intentionally noop
    }

    template<typename U>
    static FORCE_INLINE void prefetchNTA(const U* /*unused*/) {
        // Intentionally noop
    }

    FORCE_INLINE void alignedLoad(const value_type* source) {
        data[0] = source[0];
        data[1] = source[1];
        data[2] = source[2];
        data[3] = source[3];
    }

    FORCE_INLINE void unalignedLoad(const value_type* source) {
        alignedLoad(source);
    }

    FORCE_INLINE void alignedStore(value_type* dest) const {
        dest[0] = data[0];
        dest[1] = data[1];
        dest[2] = data[2];
        dest[3] = data[3];
    }

    FORCE_INLINE void unalignedStore(value_type* dest) const {
        alignedStore(dest);
    }

    FORCE_INLINE void alignedStore(value_type* dest, const Mask<4, Meta>& mask) const {
        if (mask.test(0u)) {
            dest[0] = data[0];
        }
        if (mask.test(1u)) {
            dest[1] = data[1];
        }
        if (mask.test(2u)) {
            dest[2] = data[2];
        }
        if (mask.test(3u)) {
            dest[3] = data[3];
        }
    }

    FORCE_INLINE void unalignedStore(value_type* dest, const Mask<4, Meta>& mask) const {
        alignedStore(dest, mask);
    }

    // Left to right. The float element's sum, += and -= are spelled lane by lane, constrained on the element: MSVC
    // packs four plain += or -= statements into one lane-parallel instruction and does not once they pass through a
    // per-element helper (RigLogic 5's scalar linear kernel, 839 instructions against 1079), and sum keeps the one
    // spelling. The integer element's pass through impl::add and kin, the wrap-around the SIMD forms' lane operations have.
    template<typename U = value_type>
    FORCE_INLINE typename std::enable_if<std::is_floating_point<U>::value, value_type>::type sum() const {
        return data[0] + data[1] + data[2] + data[3];
    }

    template<typename U = value_type>
    FORCE_INLINE typename std::enable_if<std::is_integral<U>::value, value_type>::type sum() const {
        return impl::add(impl::add(impl::add(data[0], data[1]), data[2]), data[3]);
    }

    template<typename U = value_type>
    FORCE_INLINE typename std::enable_if<std::is_floating_point<U>::value, T128&>::type operator+=(const T128& rhs) {
        data[0] += rhs.data[0];
        data[1] += rhs.data[1];
        data[2] += rhs.data[2];
        data[3] += rhs.data[3];
        return *this;
    }

    template<typename U = value_type>
    FORCE_INLINE typename std::enable_if<std::is_integral<U>::value, T128&>::type operator+=(const T128& rhs) {
        data[0] = impl::add(data[0], rhs.data[0]);
        data[1] = impl::add(data[1], rhs.data[1]);
        data[2] = impl::add(data[2], rhs.data[2]);
        data[3] = impl::add(data[3], rhs.data[3]);
        return *this;
    }

    template<typename U = value_type>
    FORCE_INLINE typename std::enable_if<std::is_floating_point<U>::value, T128&>::type operator-=(const T128& rhs) {
        data[0] -= rhs.data[0];
        data[1] -= rhs.data[1];
        data[2] -= rhs.data[2];
        data[3] -= rhs.data[3];
        return *this;
    }

    template<typename U = value_type>
    FORCE_INLINE typename std::enable_if<std::is_integral<U>::value, T128&>::type operator-=(const T128& rhs) {
        data[0] = impl::subtract(data[0], rhs.data[0]);
        data[1] = impl::subtract(data[1], rhs.data[1]);
        data[2] = impl::subtract(data[2], rhs.data[2]);
        data[3] = impl::subtract(data[3], rhs.data[3]);
        return *this;
    }

    FORCE_INLINE T128& operator*=(const T128& rhs) {
        data[0] *= rhs.data[0];
        data[1] *= rhs.data[1];
        data[2] *= rhs.data[2];
        data[3] *= rhs.data[3];
        return *this;
    }

    FORCE_INLINE T128& operator/=(const T128& rhs) {
        data[0] /= rhs.data[0];
        data[1] /= rhs.data[1];
        data[2] /= rhs.data[2];
        data[3] /= rhs.data[3];
        return *this;
    }

    FORCE_INLINE T128& operator&=(const T128& rhs) {
        data[0] = bitcast<value_type>(bitcast<std::uint32_t>(data[0]) & bitcast<std::uint32_t>(rhs.data[0]));
        data[1] = bitcast<value_type>(bitcast<std::uint32_t>(data[1]) & bitcast<std::uint32_t>(rhs.data[1]));
        data[2] = bitcast<value_type>(bitcast<std::uint32_t>(data[2]) & bitcast<std::uint32_t>(rhs.data[2]));
        data[3] = bitcast<value_type>(bitcast<std::uint32_t>(data[3]) & bitcast<std::uint32_t>(rhs.data[3]));
        return *this;
    }

    FORCE_INLINE T128& operator|=(const T128& rhs) {
        data[0] = bitcast<value_type>(bitcast<std::uint32_t>(data[0]) | bitcast<std::uint32_t>(rhs.data[0]));
        data[1] = bitcast<value_type>(bitcast<std::uint32_t>(data[1]) | bitcast<std::uint32_t>(rhs.data[1]));
        data[2] = bitcast<value_type>(bitcast<std::uint32_t>(data[2]) | bitcast<std::uint32_t>(rhs.data[2]));
        data[3] = bitcast<value_type>(bitcast<std::uint32_t>(data[3]) | bitcast<std::uint32_t>(rhs.data[3]));
        return *this;
    }

    FORCE_INLINE T128& operator^=(const T128& rhs) {
        data[0] = bitcast<value_type>(bitcast<std::uint32_t>(data[0]) ^ bitcast<std::uint32_t>(rhs.data[0]));
        data[1] = bitcast<value_type>(bitcast<std::uint32_t>(data[1]) ^ bitcast<std::uint32_t>(rhs.data[1]));
        data[2] = bitcast<value_type>(bitcast<std::uint32_t>(data[2]) ^ bitcast<std::uint32_t>(rhs.data[2]));
        data[3] = bitcast<value_type>(bitcast<std::uint32_t>(data[3]) ^ bitcast<std::uint32_t>(rhs.data[3]));
        return *this;
    }

    static constexpr FORCE_INLINE std::size_t size() {
        return 4u;
    }

    static constexpr FORCE_INLINE std::size_t alignment() {
#if defined(__arm__) || defined(__aarch64__) || defined(_M_ARM) || defined(_M_ARM64)
        return std::alignment_of<std::max_align_t>::value;
#else
        return sizeof(value_type) * 4u;
#endif
    }

    static constexpr FORCE_INLINE FPModel model() {
        return Mode;
    }
};

template<typename T, FPModel Mode, typename Meta>
FORCE_INLINE T128<T, Mode, Meta> operator==(const T128<T, Mode, Meta>& lhs, const T128<T, Mode, Meta>& rhs) {
    return T128<T, Mode, Meta>{bitcast<T>(static_cast<std::uint32_t>(-(lhs.data[0] == rhs.data[0]))),
                               bitcast<T>(static_cast<std::uint32_t>(-(lhs.data[1] == rhs.data[1]))),
                               bitcast<T>(static_cast<std::uint32_t>(-(lhs.data[2] == rhs.data[2]))),
                               bitcast<T>(static_cast<std::uint32_t>(-(lhs.data[3] == rhs.data[3])))};
}

template<typename T, FPModel Mode, typename Meta>
FORCE_INLINE T128<T, Mode, Meta> operator!=(const T128<T, Mode, Meta>& lhs, const T128<T, Mode, Meta>& rhs) {
    return T128<T, Mode, Meta>{bitcast<T>(static_cast<std::uint32_t>(-(lhs.data[0] != rhs.data[0]))),
                               bitcast<T>(static_cast<std::uint32_t>(-(lhs.data[1] != rhs.data[1]))),
                               bitcast<T>(static_cast<std::uint32_t>(-(lhs.data[2] != rhs.data[2]))),
                               bitcast<T>(static_cast<std::uint32_t>(-(lhs.data[3] != rhs.data[3])))};
}

template<typename T, FPModel Mode, typename Meta>
FORCE_INLINE T128<T, Mode, Meta> operator<(const T128<T, Mode, Meta>& lhs, const T128<T, Mode, Meta>& rhs) {
    return T128<T, Mode, Meta>{bitcast<T>(static_cast<std::uint32_t>(-(lhs.data[0] < rhs.data[0]))),
                               bitcast<T>(static_cast<std::uint32_t>(-(lhs.data[1] < rhs.data[1]))),
                               bitcast<T>(static_cast<std::uint32_t>(-(lhs.data[2] < rhs.data[2]))),
                               bitcast<T>(static_cast<std::uint32_t>(-(lhs.data[3] < rhs.data[3])))};
}

template<typename T, FPModel Mode, typename Meta>
FORCE_INLINE T128<T, Mode, Meta> operator<=(const T128<T, Mode, Meta>& lhs, const T128<T, Mode, Meta>& rhs) {
    return T128<T, Mode, Meta>{bitcast<T>(static_cast<std::uint32_t>(-(lhs.data[0] <= rhs.data[0]))),
                               bitcast<T>(static_cast<std::uint32_t>(-(lhs.data[1] <= rhs.data[1]))),
                               bitcast<T>(static_cast<std::uint32_t>(-(lhs.data[2] <= rhs.data[2]))),
                               bitcast<T>(static_cast<std::uint32_t>(-(lhs.data[3] <= rhs.data[3])))};
}

template<typename T, FPModel Mode, typename Meta>
FORCE_INLINE T128<T, Mode, Meta> operator>(const T128<T, Mode, Meta>& lhs, const T128<T, Mode, Meta>& rhs) {
    return T128<T, Mode, Meta>{bitcast<T>(static_cast<std::uint32_t>(-(lhs.data[0] > rhs.data[0]))),
                               bitcast<T>(static_cast<std::uint32_t>(-(lhs.data[1] > rhs.data[1]))),
                               bitcast<T>(static_cast<std::uint32_t>(-(lhs.data[2] > rhs.data[2]))),
                               bitcast<T>(static_cast<std::uint32_t>(-(lhs.data[3] > rhs.data[3])))};
}

template<typename T, FPModel Mode, typename Meta>
FORCE_INLINE T128<T, Mode, Meta> operator>=(const T128<T, Mode, Meta>& lhs, const T128<T, Mode, Meta>& rhs) {
    return T128<T, Mode, Meta>{bitcast<T>(static_cast<std::uint32_t>(-(lhs.data[0] >= rhs.data[0]))),
                               bitcast<T>(static_cast<std::uint32_t>(-(lhs.data[1] >= rhs.data[1]))),
                               bitcast<T>(static_cast<std::uint32_t>(-(lhs.data[2] >= rhs.data[2]))),
                               bitcast<T>(static_cast<std::uint32_t>(-(lhs.data[3] >= rhs.data[3])))};
}

template<typename T, FPModel Mode, typename Meta>
FORCE_INLINE T128<T, Mode, Meta> operator+(const T128<T, Mode, Meta>& lhs, const T128<T, Mode, Meta>& rhs) {
    return T128<T, Mode, Meta>(lhs) += rhs;
}

template<typename T, FPModel Mode, typename Meta>
FORCE_INLINE T128<T, Mode, Meta> operator-(const T128<T, Mode, Meta>& lhs, const T128<T, Mode, Meta>& rhs) {
    return T128<T, Mode, Meta>(lhs) -= rhs;
}

template<typename T, FPModel Mode, typename Meta>
FORCE_INLINE T128<T, Mode, Meta> operator*(const T128<T, Mode, Meta>& lhs, const T128<T, Mode, Meta>& rhs) {
    return T128<T, Mode, Meta>(lhs) *= rhs;
}

template<typename T, FPModel Mode, typename Meta>
FORCE_INLINE T128<T, Mode, Meta> operator/(const T128<T, Mode, Meta>& lhs, const T128<T, Mode, Meta>& rhs) {
    return T128<T, Mode, Meta>(lhs) /= rhs;
}

template<typename T, FPModel Mode, typename Meta>
FORCE_INLINE T128<T, Mode, Meta> operator&(const T128<T, Mode, Meta>& lhs, const T128<T, Mode, Meta>& rhs) {
    return T128<T, Mode, Meta>(lhs) &= rhs;
}

template<typename T, FPModel Mode, typename Meta>
FORCE_INLINE T128<T, Mode, Meta> operator|(const T128<T, Mode, Meta>& lhs, const T128<T, Mode, Meta>& rhs) {
    return T128<T, Mode, Meta>(lhs) |= rhs;
}

template<typename T, FPModel Mode, typename Meta>
FORCE_INLINE T128<T, Mode, Meta> operator^(const T128<T, Mode, Meta>& lhs, const T128<T, Mode, Meta>& rhs) {
    return T128<T, Mode, Meta>(lhs) ^= rhs;
}

template<typename T, FPModel Mode, typename Meta>
FORCE_INLINE T128<T, Mode, Meta> operator~(const T128<T, Mode, Meta>& rhs) {
    return T128<T, Mode, Meta>(bitcast<T>(~bitcast<std::uint32_t>(rhs.data[0])),
                               bitcast<T>(~bitcast<std::uint32_t>(rhs.data[1])),
                               bitcast<T>(~bitcast<std::uint32_t>(rhs.data[2])),
                               bitcast<T>(~bitcast<std::uint32_t>(rhs.data[3])));
}

template<typename T, FPModel Mode, typename Meta>
FORCE_INLINE void transpose(T128<T, Mode, Meta>& row0,
                            T128<T, Mode, Meta>& row1,
                            T128<T, Mode, Meta>& row2,
                            T128<T, Mode, Meta>& row3) {
    T128<T, Mode, Meta> transposed0{row0.data[0], row1.data[0], row2.data[0], row3.data[0]};
    T128<T, Mode, Meta> transposed1{row0.data[1], row1.data[1], row2.data[1], row3.data[1]};
    T128<T, Mode, Meta> transposed2{row0.data[2], row1.data[2], row2.data[2], row3.data[2]};
    T128<T, Mode, Meta> transposed3{row0.data[3], row1.data[3], row2.data[3], row3.data[3]};
    row0 = transposed0;
    row1 = transposed1;
    row2 = transposed2;
    row3 = transposed3;
}

// Lane-wise a*b + c via std::fma for correct rounding (single rounded op).
// Compilers usually lower this to vfmadd / vfma when targeting an FMA-capable
// ISA, and to a libm call otherwise. The scalar path isn't perf-critical, so
// prefer correctness over speed here.
template<typename T, FPModel Mode, typename Meta>
FORCE_INLINE typename std::enable_if<std::is_floating_point<T>::value, T128<T, Mode, Meta>>::type
fma(const T128<T, Mode, Meta>& a, const T128<T, Mode, Meta>& b, const T128<T, Mode, Meta>& c) {
    return T128<T, Mode, Meta>{std::fma(a.data[0], b.data[0], c.data[0]),
                               std::fma(a.data[1], b.data[1], c.data[1]),
                               std::fma(a.data[2], b.data[2], c.data[2]),
                               std::fma(a.data[3], b.data[3], c.data[3])};
}

// rcp is 1 / x: exact on the scalar backend, an estimate on the SIMD ones (SSE and AVX rcpps, relative error at most
// 1.5 * 2^-12; AVX-512 rcp14ps, below 2^-14; NEON vrecpe refined by one Newton-Raphson step, about 2^-16). Every backend
// gives +-inf for +-0, +-0 for +-inf and NaN for NaN; the bound holds for 2^-125 <= |x| <= 2^125, outside which a SIMD
// estimate may flush to an infinity or a zero of x's sign.
template<typename T, FPModel Mode, typename Meta>
FORCE_INLINE typename std::enable_if<std::is_floating_point<T>::value, T128<T, Mode, Meta>>::type
rcp(const T128<T, Mode, Meta>& rhs) {
    return T128<T, Mode, Meta>{T(1) / rhs.data[0], T(1) / rhs.data[1], T(1) / rhs.data[2], T(1) / rhs.data[3]};
}

// min and max are the x86 instructions' element-wise lhs < rhs ? lhs : rhs and lhs > rhs ? lhs : rhs on every backend:
// a NaN in either operand, or two zeros of either sign, give rhs. The names are parenthesized against a min / max
// function-like macro (windows.h without NOMINMAX).
template<typename T, FPModel Mode, typename Meta>
FORCE_INLINE T128<T, Mode, Meta>(min)(const T128<T, Mode, Meta>& lhs, const T128<T, Mode, Meta>& rhs) {
    return T128<T, Mode, Meta>{lhs.data[0] < rhs.data[0] ? lhs.data[0] : rhs.data[0],
                               lhs.data[1] < rhs.data[1] ? lhs.data[1] : rhs.data[1],
                               lhs.data[2] < rhs.data[2] ? lhs.data[2] : rhs.data[2],
                               lhs.data[3] < rhs.data[3] ? lhs.data[3] : rhs.data[3]};
}

template<typename T, FPModel Mode, typename Meta>
FORCE_INLINE T128<T, Mode, Meta>(max)(const T128<T, Mode, Meta>& lhs, const T128<T, Mode, Meta>& rhs) {
    return T128<T, Mode, Meta>{lhs.data[0] > rhs.data[0] ? lhs.data[0] : rhs.data[0],
                               lhs.data[1] > rhs.data[1] ? lhs.data[1] : rhs.data[1],
                               lhs.data[2] > rhs.data[2] ? lhs.data[2] : rhs.data[2],
                               lhs.data[3] > rhs.data[3] ? lhs.data[3] : rhs.data[3]};
}

template<typename T, FPModel Mode, typename Meta>
FORCE_INLINE T128<T, Mode, Meta> abs(const T128<T, Mode, Meta>& rhs) {
    using IsFloat = std::is_floating_point<typename T128<T, Mode, Meta>::value_type>;
    return {impl::abs(rhs.data[0], IsFloat{}),
            impl::abs(rhs.data[1], IsFloat{}),
            impl::abs(rhs.data[2], IsFloat{}),
            impl::abs(rhs.data[3], IsFloat{})};
}

template<typename T, FPModel Mode, typename Meta>
FORCE_INLINE T128<T, Mode, Meta> andnot(const T128<T, Mode, Meta>& lhs, const T128<T, Mode, Meta>& rhs) {
    return ~lhs & rhs;
}

template<typename T, FPModel Mode, typename Meta>
FORCE_INLINE typename std::enable_if<std::is_floating_point<T>::value, T128<T, Mode, Meta>>::type
rsqrt(const T128<T, Mode, Meta>& rhs) {
#ifndef TRIMD_ENABLE_FAST_INVERSE_SQRT
    return T128<T, Mode, Meta>{1.0f / std::sqrt(rhs.data[0]),
                               1.0f / std::sqrt(rhs.data[1]),
                               1.0f / std::sqrt(rhs.data[2]),
                               1.0f / std::sqrt(rhs.data[3])};
#else
    std::uint32_t asInts[4];
    std::memcpy(asInts, rhs.data.data(), sizeof(asInts));
    asInts[0] = 0x5f1ffff9 - (asInts[0] >> 1);
    asInts[1] = 0x5f1ffff9 - (asInts[1] >> 1);
    asInts[2] = 0x5f1ffff9 - (asInts[2] >> 1);
    asInts[3] = 0x5f1ffff9 - (asInts[3] >> 1);
    T128<T, Mode, Meta> result;
    std::memcpy(result.data.data(), asInts, sizeof(asInts));
    result.data[0] *= 0.703952253f * (2.38924456f - rhs.data[0] * result.data[0] * result.data[0]);
    result.data[1] *= 0.703952253f * (2.38924456f - rhs.data[1] * result.data[1] * result.data[1]);
    result.data[2] *= 0.703952253f * (2.38924456f - rhs.data[2] * result.data[2] * result.data[2]);
    result.data[3] *= 0.703952253f * (2.38924456f - rhs.data[3] * result.data[3] * result.data[3]);
    return result;
#endif  // TRIMD_ENABLE_FAST_INVERSE_SQRT
}

template<typename T, FPModel Mode, typename Meta>
FORCE_INLINE T128<T, Mode, Meta> select(const T128<T, Mode, Meta>& condition,
                                        const T128<T, Mode, Meta>& a,
                                        const T128<T, Mode, Meta>& b) {
    return (condition & a) | andnot(condition, b);
}

template<typename T, FPModel Mode, typename Meta>
FORCE_INLINE typename std::enable_if<std::is_floating_point<T>::value, T128<T, Mode, Meta>>::type
copysign(const T128<T, Mode, Meta>& magnitude, const T128<T, Mode, Meta>& sign) {
    return {impl::copysign(magnitude.data[0], sign.data[0]),
            impl::copysign(magnitude.data[1], sign.data[1]),
            impl::copysign(magnitude.data[2], sign.data[2]),
            impl::copysign(magnitude.data[3], sign.data[3])};
}

template<typename T, FPModel Mode, typename Meta>
FORCE_INLINE typename std::enable_if<std::is_floating_point<T>::value, T128<T, Mode, Meta>>::type
sqrt(const T128<T, Mode, Meta>& v) {
    return {std::sqrt(v.data[0]), std::sqrt(v.data[1]), std::sqrt(v.data[2]), std::sqrt(v.data[3])};
}

template<typename T, FPModel Mode, typename Meta>
FORCE_INLINE T128<T, Mode, Meta> operator-(const T128<T, Mode, Meta>& v) {
    using IsFloat = std::is_floating_point<typename T128<T, Mode, Meta>::value_type>;
    return {impl::negate(v.data[0], IsFloat{}),
            impl::negate(v.data[1], IsFloat{}),
            impl::negate(v.data[2], IsFloat{}),
            impl::negate(v.data[3], IsFloat{})};
}

template<typename T, FPModel Mode, typename Meta>
FORCE_INLINE typename std::enable_if<std::is_floating_point<T>::value, T128<T, Mode, Meta>>::type
sin(const T128<T, Mode, Meta>& v) {
    return impl::apply(v, [](T x) { return std::sin(x); });
}

template<typename T, FPModel Mode, typename Meta>
FORCE_INLINE typename std::enable_if<std::is_floating_point<T>::value, T128<T, Mode, Meta>>::type
cos(const T128<T, Mode, Meta>& v) {
    return impl::apply(v, [](T x) { return std::cos(x); });
}

template<typename T, FPModel Mode, typename Meta>
FORCE_INLINE typename std::enable_if<std::is_floating_point<T>::value, T128<T, Mode, Meta>>::type
asin(const T128<T, Mode, Meta>& v) {
    return impl::apply(v, [](T x) { return std::asin(x); });
}

template<typename T, FPModel Mode, typename Meta>
FORCE_INLINE typename std::enable_if<std::is_floating_point<T>::value, T128<T, Mode, Meta>>::type
acos(const T128<T, Mode, Meta>& v) {
    return impl::apply(v, [](T x) { return std::acos(x); });
}

template<typename T, FPModel Mode, typename Meta>
FORCE_INLINE typename std::enable_if<std::is_floating_point<T>::value, T128<T, Mode, Meta>>::type
atan2(const T128<T, Mode, Meta>& y, const T128<T, Mode, Meta>& x) {
    return impl::apply(y, x, [](T a, T b) { return std::atan2(a, b); });
}

// The one-lane form of the scalar backend: T128's surface over one element, so a template written for the lane vectors
// instantiates over it unchanged and a one-lane path runs the vectors' operations and libm calls element for element,
// under a type whose FPModel tag reaches every symbol instantiated over it, which a plain `float` lacks, plus
// `value()`, the element, which only the one-lane forms have. A one-row matrix is its own transpose, so there is no
// `transpose` over it.
template<typename T, FPModel Mode = FPModel::Precise, typename Meta = void>
struct T32 {
    using value_type = typename std::remove_cv<T>::type;
    using meta = Meta;

    static_assert(sizeof(value_type) == 4, "Only 32-bit types are supported");

    value_type data;

    FORCE_INLINE T32() :
        data{} {
    }

    explicit FORCE_INLINE T32(value_type value) :
        data{value} {
    }

    static FORCE_INLINE T32 fromAlignedSource(const value_type* source) {
        return T32{source[0]};
    }

    static FORCE_INLINE T32 fromUnalignedSource(const value_type* source) {
        return T32{source[0]};
    }

    static FORCE_INLINE T32 loadSingleValue(const value_type* source) {
        return T32{source[0]};
    }

    template<typename U>
    static FORCE_INLINE void prefetchT0(const U* /*unused*/) {
        // Intentionally noop
    }

    template<typename U>
    static FORCE_INLINE void prefetchT1(const U* /*unused*/) {
        // Intentionally noop
    }

    template<typename U>
    static FORCE_INLINE void prefetchT2(const U* /*unused*/) {
        // Intentionally noop
    }

    template<typename U>
    static FORCE_INLINE void prefetchNTA(const U* /*unused*/) {
        // Intentionally noop
    }

    FORCE_INLINE void alignedLoad(const value_type* source) {
        data = source[0];
    }

    FORCE_INLINE void unalignedLoad(const value_type* source) {
        data = source[0];
    }

    FORCE_INLINE void alignedStore(value_type* dest) const {
        dest[0] = data;
    }

    FORCE_INLINE void unalignedStore(value_type* dest) const {
        dest[0] = data;
    }

    FORCE_INLINE void alignedStore(value_type* dest, const Mask<1, Meta>& mask) const {
        if (mask.test(0u)) {
            dest[0] = data;
        }
    }

    FORCE_INLINE void unalignedStore(value_type* dest, const Mask<1, Meta>& mask) const {
        alignedStore(dest, mask);
    }

    FORCE_INLINE value_type TRIMD_VECTORCALL sum() const {
        return data;
    }

    FORCE_INLINE value_type TRIMD_VECTORCALL value() const {
        return data;
    }

    template<typename U = value_type>
    FORCE_INLINE typename std::enable_if<std::is_floating_point<U>::value, T32&>::type operator+=(const T32& rhs) {
        data += rhs.data;
        return *this;
    }

    template<typename U = value_type>
    FORCE_INLINE typename std::enable_if<std::is_integral<U>::value, T32&>::type operator+=(const T32& rhs) {
        data = impl::add(data, rhs.data);
        return *this;
    }

    template<typename U = value_type>
    FORCE_INLINE typename std::enable_if<std::is_floating_point<U>::value, T32&>::type operator-=(const T32& rhs) {
        data -= rhs.data;
        return *this;
    }

    template<typename U = value_type>
    FORCE_INLINE typename std::enable_if<std::is_integral<U>::value, T32&>::type operator-=(const T32& rhs) {
        data = impl::subtract(data, rhs.data);
        return *this;
    }

    FORCE_INLINE T32& operator*=(const T32& rhs) {
        data *= rhs.data;
        return *this;
    }

    FORCE_INLINE T32& operator/=(const T32& rhs) {
        data /= rhs.data;
        return *this;
    }

    FORCE_INLINE T32& operator&=(const T32& rhs) {
        data = bitcast<value_type>(bitcast<std::uint32_t>(data) & bitcast<std::uint32_t>(rhs.data));
        return *this;
    }

    FORCE_INLINE T32& operator|=(const T32& rhs) {
        data = bitcast<value_type>(bitcast<std::uint32_t>(data) | bitcast<std::uint32_t>(rhs.data));
        return *this;
    }

    FORCE_INLINE T32& operator^=(const T32& rhs) {
        data = bitcast<value_type>(bitcast<std::uint32_t>(data) ^ bitcast<std::uint32_t>(rhs.data));
        return *this;
    }

    static constexpr FORCE_INLINE std::size_t size() {
        return 1u;
    }

    static constexpr FORCE_INLINE std::size_t alignment() {
        return sizeof(value_type);
    }

    static constexpr FORCE_INLINE FPModel model() {
        return Mode;
    }
};

template<typename T, FPModel Mode, typename Meta>
FORCE_INLINE T32<T, Mode, Meta> operator==(const T32<T, Mode, Meta>& lhs, const T32<T, Mode, Meta>& rhs) {
    return T32<T, Mode, Meta>{bitcast<T>(static_cast<std::uint32_t>(-(lhs.data == rhs.data)))};
}

template<typename T, FPModel Mode, typename Meta>
FORCE_INLINE T32<T, Mode, Meta> operator!=(const T32<T, Mode, Meta>& lhs, const T32<T, Mode, Meta>& rhs) {
    return T32<T, Mode, Meta>{bitcast<T>(static_cast<std::uint32_t>(-(lhs.data != rhs.data)))};
}

template<typename T, FPModel Mode, typename Meta>
FORCE_INLINE T32<T, Mode, Meta> operator<(const T32<T, Mode, Meta>& lhs, const T32<T, Mode, Meta>& rhs) {
    return T32<T, Mode, Meta>{bitcast<T>(static_cast<std::uint32_t>(-(lhs.data < rhs.data)))};
}

template<typename T, FPModel Mode, typename Meta>
FORCE_INLINE T32<T, Mode, Meta> operator<=(const T32<T, Mode, Meta>& lhs, const T32<T, Mode, Meta>& rhs) {
    return T32<T, Mode, Meta>{bitcast<T>(static_cast<std::uint32_t>(-(lhs.data <= rhs.data)))};
}

template<typename T, FPModel Mode, typename Meta>
FORCE_INLINE T32<T, Mode, Meta> operator>(const T32<T, Mode, Meta>& lhs, const T32<T, Mode, Meta>& rhs) {
    return T32<T, Mode, Meta>{bitcast<T>(static_cast<std::uint32_t>(-(lhs.data > rhs.data)))};
}

template<typename T, FPModel Mode, typename Meta>
FORCE_INLINE T32<T, Mode, Meta> operator>=(const T32<T, Mode, Meta>& lhs, const T32<T, Mode, Meta>& rhs) {
    return T32<T, Mode, Meta>{bitcast<T>(static_cast<std::uint32_t>(-(lhs.data >= rhs.data)))};
}

template<typename T, FPModel Mode, typename Meta>
FORCE_INLINE T32<T, Mode, Meta> operator+(const T32<T, Mode, Meta>& lhs, const T32<T, Mode, Meta>& rhs) {
    return T32<T, Mode, Meta>(lhs) += rhs;
}

template<typename T, FPModel Mode, typename Meta>
FORCE_INLINE T32<T, Mode, Meta> operator-(const T32<T, Mode, Meta>& lhs, const T32<T, Mode, Meta>& rhs) {
    return T32<T, Mode, Meta>(lhs) -= rhs;
}

template<typename T, FPModel Mode, typename Meta>
FORCE_INLINE T32<T, Mode, Meta> operator*(const T32<T, Mode, Meta>& lhs, const T32<T, Mode, Meta>& rhs) {
    return T32<T, Mode, Meta>(lhs) *= rhs;
}

template<typename T, FPModel Mode, typename Meta>
FORCE_INLINE T32<T, Mode, Meta> operator/(const T32<T, Mode, Meta>& lhs, const T32<T, Mode, Meta>& rhs) {
    return T32<T, Mode, Meta>(lhs) /= rhs;
}

template<typename T, FPModel Mode, typename Meta>
FORCE_INLINE T32<T, Mode, Meta> operator&(const T32<T, Mode, Meta>& lhs, const T32<T, Mode, Meta>& rhs) {
    return T32<T, Mode, Meta>(lhs) &= rhs;
}

template<typename T, FPModel Mode, typename Meta>
FORCE_INLINE T32<T, Mode, Meta> operator|(const T32<T, Mode, Meta>& lhs, const T32<T, Mode, Meta>& rhs) {
    return T32<T, Mode, Meta>(lhs) |= rhs;
}

template<typename T, FPModel Mode, typename Meta>
FORCE_INLINE T32<T, Mode, Meta> operator^(const T32<T, Mode, Meta>& lhs, const T32<T, Mode, Meta>& rhs) {
    return T32<T, Mode, Meta>(lhs) ^= rhs;
}

template<typename T, FPModel Mode, typename Meta>
FORCE_INLINE T32<T, Mode, Meta> operator~(const T32<T, Mode, Meta>& rhs) {
    return T32<T, Mode, Meta>{bitcast<T>(~bitcast<std::uint32_t>(rhs.data))};
}

template<typename T, FPModel Mode, typename Meta>
FORCE_INLINE typename std::enable_if<std::is_floating_point<T>::value, T32<T, Mode, Meta>>::type
fma(const T32<T, Mode, Meta>& a, const T32<T, Mode, Meta>& b, const T32<T, Mode, Meta>& c) {
    return T32<T, Mode, Meta>{std::fma(a.data, b.data, c.data)};
}

template<typename T, FPModel Mode, typename Meta>
FORCE_INLINE typename std::enable_if<std::is_floating_point<T>::value, T32<T, Mode, Meta>>::type
rcp(const T32<T, Mode, Meta>& rhs) {
    return T32<T, Mode, Meta>{T(1) / rhs.data};
}

template<typename T, FPModel Mode, typename Meta>
FORCE_INLINE T32<T, Mode, Meta>(min)(const T32<T, Mode, Meta>& lhs, const T32<T, Mode, Meta>& rhs) {
    return T32<T, Mode, Meta>{lhs.data < rhs.data ? lhs.data : rhs.data};
}

template<typename T, FPModel Mode, typename Meta>
FORCE_INLINE T32<T, Mode, Meta>(max)(const T32<T, Mode, Meta>& lhs, const T32<T, Mode, Meta>& rhs) {
    return T32<T, Mode, Meta>{lhs.data > rhs.data ? lhs.data : rhs.data};
}

template<typename T, FPModel Mode, typename Meta>
FORCE_INLINE T32<T, Mode, Meta> abs(const T32<T, Mode, Meta>& rhs) {
    using IsFloat = std::is_floating_point<typename T32<T, Mode, Meta>::value_type>;
    return T32<T, Mode, Meta>{impl::abs(rhs.data, IsFloat{})};
}

template<typename T, FPModel Mode, typename Meta>
FORCE_INLINE T32<T, Mode, Meta> andnot(const T32<T, Mode, Meta>& lhs, const T32<T, Mode, Meta>& rhs) {
    return ~lhs & rhs;
}

template<typename T, FPModel Mode, typename Meta>
FORCE_INLINE typename std::enable_if<std::is_floating_point<T>::value, T32<T, Mode, Meta>>::type
rsqrt(const T32<T, Mode, Meta>& rhs) {
#ifndef TRIMD_ENABLE_FAST_INVERSE_SQRT
    return T32<T, Mode, Meta>{1.0f / std::sqrt(rhs.data)};
#else
    T32<T, Mode, Meta> result{bitcast<T>(0x5f1ffff9u - (bitcast<std::uint32_t>(rhs.data) >> 1))};
    result.data *= 0.703952253f * (2.38924456f - rhs.data * result.data * result.data);
    return result;
#endif  // TRIMD_ENABLE_FAST_INVERSE_SQRT
}

template<typename T, FPModel Mode, typename Meta>
FORCE_INLINE T32<T, Mode, Meta> select(const T32<T, Mode, Meta>& condition,
                                       const T32<T, Mode, Meta>& a,
                                       const T32<T, Mode, Meta>& b) {
    return (condition & a) | andnot(condition, b);
}

template<typename T, FPModel Mode, typename Meta>
FORCE_INLINE typename std::enable_if<std::is_floating_point<T>::value, T32<T, Mode, Meta>>::type
copysign(const T32<T, Mode, Meta>& magnitude, const T32<T, Mode, Meta>& sign) {
    return T32<T, Mode, Meta>{impl::copysign(magnitude.data, sign.data)};
}

template<typename T, FPModel Mode, typename Meta>
FORCE_INLINE typename std::enable_if<std::is_floating_point<T>::value, T32<T, Mode, Meta>>::type
sqrt(const T32<T, Mode, Meta>& v) {
    return T32<T, Mode, Meta>{std::sqrt(v.data)};
}

template<typename T, FPModel Mode, typename Meta>
FORCE_INLINE T32<T, Mode, Meta> operator-(const T32<T, Mode, Meta>& v) {
    return T32<T, Mode, Meta>{impl::negate(v.data, std::is_floating_point<typename T32<T, Mode, Meta>::value_type>{})};
}

template<typename T, FPModel Mode, typename Meta>
FORCE_INLINE typename std::enable_if<std::is_floating_point<T>::value, T32<T, Mode, Meta>>::type
sin(const T32<T, Mode, Meta>& v) {
    return impl::apply(v, [](T x) { return std::sin(x); });
}

template<typename T, FPModel Mode, typename Meta>
FORCE_INLINE typename std::enable_if<std::is_floating_point<T>::value, T32<T, Mode, Meta>>::type
cos(const T32<T, Mode, Meta>& v) {
    return impl::apply(v, [](T x) { return std::cos(x); });
}

template<typename T, FPModel Mode, typename Meta>
FORCE_INLINE typename std::enable_if<std::is_floating_point<T>::value, T32<T, Mode, Meta>>::type
asin(const T32<T, Mode, Meta>& v) {
    return impl::apply(v, [](T x) { return std::asin(x); });
}

template<typename T, FPModel Mode, typename Meta>
FORCE_INLINE typename std::enable_if<std::is_floating_point<T>::value, T32<T, Mode, Meta>>::type
acos(const T32<T, Mode, Meta>& v) {
    return impl::apply(v, [](T x) { return std::acos(x); });
}

template<typename T, FPModel Mode, typename Meta>
FORCE_INLINE typename std::enable_if<std::is_floating_point<T>::value, T32<T, Mode, Meta>>::type
atan2(const T32<T, Mode, Meta>& y, const T32<T, Mode, Meta>& x) {
    return impl::apply(y, x, [](T a, T b) { return std::atan2(a, b); });
}

// TD128: two double lanes in the float vectors' shape, for kernels that need double precision (accumulations,
// solver steps) beside float data. The SSE module's TD128 (__m128d), the NEON module's on AArch64 (float64x2_t), the AVX
// module's TD256 (__m256d) and the AVX-512 module's TD512 (__m512d) are its SIMD forms, D256 / D512 composites of it
// elsewhere, and trimd::D128 / D256 / D512 the widest native one per width, as for the floats. The surface is the float
// vectors' with these differences: the fromUnalignedSource(const float*) overload widens size() floats (exactly) and the
// unalignedStore(float*) overload rounds the lanes to float (to nearest, with the infinity of the lane's sign beyond the
// float range: the IEEE conversion, as cvtpd2ps, fcvtn and the scalar form perform it), as the float vectors' half-float
// overloads convert (the composites forward both to their halves); sum() adds in one fixed tree, d0 + d1 per pair and the
// pairs' sums added, so a width's sum has the same bits on every backend; operator/ and sqrt are IEEE on every backend;
// rcp and rsqrt are the exact 1 / x and 1 / sqrt(x) where the tier has no double estimate (the scalar tier, SSE, AVX) and
// the estimate where it has one (AVX-512F's rcp14 / rsqrt14, AArch64's vrecpe / vrsqrte with one Newton-Raphson step),
// with the float vectors' error bounds for 2^-1021 <= |x| <= 2^1021 (rsqrt: a positive x), outside which an estimate, or
// the square the AArch64 rsqrt refines through, may flush to zero or an infinity. Not provided: transpose, the prefetch
// members (a float vector's do the same), the half-float loads and every float* form but fromUnalignedSource and
// unalignedStore; LaneOf has no one-lane double form.
template<FPModel Mode = FPModel::Precise, typename Meta = void>
struct TD128 {
    using value_type = double;
    using meta = Meta;

    std::array<double, 2> data;

    FORCE_INLINE TD128() :
        data{} {
    }

    explicit FORCE_INLINE TD128(double value) :
        data{{value, value}} {
    }

    FORCE_INLINE TD128(double v1, double v2) :
        data{{v1, v2}} {
    }

    static FORCE_INLINE TD128 fromAlignedSource(const double* source) {
        return TD128{source[0], source[1]};
    }

    static FORCE_INLINE TD128 fromUnalignedSource(const double* source) {
        return TD128{source[0], source[1]};
    }

    static FORCE_INLINE TD128 fromUnalignedSource(const float* source) {
        return TD128{static_cast<double>(source[0]), static_cast<double>(source[1])};
    }

    static FORCE_INLINE TD128 loadSingleValue(const double* source) {
        return TD128{source[0], 0.0};
    }

    FORCE_INLINE void alignedLoad(const double* source) {
        data = {{source[0], source[1]}};
    }

    FORCE_INLINE void unalignedLoad(const double* source) {
        data = {{source[0], source[1]}};
    }

    FORCE_INLINE void alignedStore(double* dest) const {
        dest[0] = data[0];
        dest[1] = data[1];
    }

    FORCE_INLINE void unalignedStore(double* dest) const {
        dest[0] = data[0];
        dest[1] = data[1];
    }

    FORCE_INLINE void unalignedStore(float* dest) const {
        dest[0] = narrow(data[0]);
        dest[1] = narrow(data[1]);
    }

    FORCE_INLINE void alignedStore(double* dest, const Mask<2, Meta>& mask) const {
        if (mask.test(0u)) {
            dest[0] = data[0];
        }
        if (mask.test(1u)) {
            dest[1] = data[1];
        }
    }

    FORCE_INLINE void unalignedStore(double* dest, const Mask<2, Meta>& mask) const {
        alignedStore(dest, mask);
    }

    FORCE_INLINE void unalignedStore(float* dest, const Mask<2, Meta>& mask) const {
        if (mask.test(0u)) {
            dest[0] = narrow(data[0]);
        }
        if (mask.test(1u)) {
            dest[1] = narrow(data[1]);
        }
    }

    FORCE_INLINE double sum() const {
        return data[0] + data[1];
    }

    FORCE_INLINE TD128& operator+=(const TD128& rhs) {
        data[0] += rhs.data[0];
        data[1] += rhs.data[1];
        return *this;
    }

    FORCE_INLINE TD128& operator-=(const TD128& rhs) {
        data[0] -= rhs.data[0];
        data[1] -= rhs.data[1];
        return *this;
    }

    FORCE_INLINE TD128& operator*=(const TD128& rhs) {
        data[0] *= rhs.data[0];
        data[1] *= rhs.data[1];
        return *this;
    }

    FORCE_INLINE TD128& operator/=(const TD128& rhs) {
        data[0] /= rhs.data[0];
        data[1] /= rhs.data[1];
        return *this;
    }

    FORCE_INLINE TD128& operator&=(const TD128& rhs) {
        data = {{bitcast<double>(bitcast<std::uint64_t>(data[0]) & bitcast<std::uint64_t>(rhs.data[0])),
                 bitcast<double>(bitcast<std::uint64_t>(data[1]) & bitcast<std::uint64_t>(rhs.data[1]))}};
        return *this;
    }

    FORCE_INLINE TD128& operator|=(const TD128& rhs) {
        data = {{bitcast<double>(bitcast<std::uint64_t>(data[0]) | bitcast<std::uint64_t>(rhs.data[0])),
                 bitcast<double>(bitcast<std::uint64_t>(data[1]) | bitcast<std::uint64_t>(rhs.data[1]))}};
        return *this;
    }

    FORCE_INLINE TD128& operator^=(const TD128& rhs) {
        data = {{bitcast<double>(bitcast<std::uint64_t>(data[0]) ^ bitcast<std::uint64_t>(rhs.data[0])),
                 bitcast<double>(bitcast<std::uint64_t>(data[1]) ^ bitcast<std::uint64_t>(rhs.data[1]))}};
        return *this;
    }

    static constexpr FORCE_INLINE std::size_t size() {
        return 2u;
    }

    static constexpr FORCE_INLINE std::size_t alignment() {
        return T128<float, Mode, Meta>::alignment();
    }

    static constexpr FORCE_INLINE FPModel model() {
        return Mode;
    }

private:
    // The C++ narrowing of a value beyond the float range is undefined; the IEEE narrowing every backend performs gives
    // the infinity, so the scalar form does the same explicitly: from FLT_MAX plus half an ulp on (2^128 - 2^103, the tie
    // that rounds to even, so up) the infinity of the lane's sign, between FLT_MAX and that tie FLT_MAX of the lane's
    // sign, below it the value, and one cast of the selection, so that no out-of-range value reaches the cast, a folded
    // constant included (MSVC's C4756); a NaN compares false and is cast.
    static FORCE_INLINE float narrow(double value) {
        const double limit = 3.4028235677973366e38;
        const double most = static_cast<double>(std::numeric_limits<float>::max());
        const double inf = std::numeric_limits<double>::infinity();
        const double magnitude = std::fabs(value);
        const double held = magnitude > most ? std::copysign(most, value) : value;
        return static_cast<float>(magnitude >= limit ? std::copysign(inf, value) : held);
    }
};

template<FPModel Mode, typename Meta>
FORCE_INLINE TD128<Mode, Meta> operator==(const TD128<Mode, Meta>& lhs, const TD128<Mode, Meta>& rhs) {
    return TD128<Mode, Meta>{bitcast<double>(static_cast<std::uint64_t>(-(lhs.data[0] == rhs.data[0]))),
                             bitcast<double>(static_cast<std::uint64_t>(-(lhs.data[1] == rhs.data[1])))};
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TD128<Mode, Meta> operator!=(const TD128<Mode, Meta>& lhs, const TD128<Mode, Meta>& rhs) {
    return TD128<Mode, Meta>{bitcast<double>(static_cast<std::uint64_t>(-(lhs.data[0] != rhs.data[0]))),
                             bitcast<double>(static_cast<std::uint64_t>(-(lhs.data[1] != rhs.data[1])))};
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TD128<Mode, Meta> operator<(const TD128<Mode, Meta>& lhs, const TD128<Mode, Meta>& rhs) {
    return TD128<Mode, Meta>{bitcast<double>(static_cast<std::uint64_t>(-(lhs.data[0] < rhs.data[0]))),
                             bitcast<double>(static_cast<std::uint64_t>(-(lhs.data[1] < rhs.data[1])))};
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TD128<Mode, Meta> operator<=(const TD128<Mode, Meta>& lhs, const TD128<Mode, Meta>& rhs) {
    return TD128<Mode, Meta>{bitcast<double>(static_cast<std::uint64_t>(-(lhs.data[0] <= rhs.data[0]))),
                             bitcast<double>(static_cast<std::uint64_t>(-(lhs.data[1] <= rhs.data[1])))};
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TD128<Mode, Meta> operator>(const TD128<Mode, Meta>& lhs, const TD128<Mode, Meta>& rhs) {
    return TD128<Mode, Meta>{bitcast<double>(static_cast<std::uint64_t>(-(lhs.data[0] > rhs.data[0]))),
                             bitcast<double>(static_cast<std::uint64_t>(-(lhs.data[1] > rhs.data[1])))};
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TD128<Mode, Meta> operator>=(const TD128<Mode, Meta>& lhs, const TD128<Mode, Meta>& rhs) {
    return TD128<Mode, Meta>{bitcast<double>(static_cast<std::uint64_t>(-(lhs.data[0] >= rhs.data[0]))),
                             bitcast<double>(static_cast<std::uint64_t>(-(lhs.data[1] >= rhs.data[1])))};
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TD128<Mode, Meta> operator+(const TD128<Mode, Meta>& lhs, const TD128<Mode, Meta>& rhs) {
    return TD128<Mode, Meta>(lhs) += rhs;
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TD128<Mode, Meta> operator-(const TD128<Mode, Meta>& lhs, const TD128<Mode, Meta>& rhs) {
    return TD128<Mode, Meta>(lhs) -= rhs;
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TD128<Mode, Meta> operator*(const TD128<Mode, Meta>& lhs, const TD128<Mode, Meta>& rhs) {
    return TD128<Mode, Meta>(lhs) *= rhs;
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TD128<Mode, Meta> operator/(const TD128<Mode, Meta>& lhs, const TD128<Mode, Meta>& rhs) {
    return TD128<Mode, Meta>(lhs) /= rhs;
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TD128<Mode, Meta> operator&(const TD128<Mode, Meta>& lhs, const TD128<Mode, Meta>& rhs) {
    return TD128<Mode, Meta>(lhs) &= rhs;
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TD128<Mode, Meta> operator|(const TD128<Mode, Meta>& lhs, const TD128<Mode, Meta>& rhs) {
    return TD128<Mode, Meta>(lhs) |= rhs;
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TD128<Mode, Meta> operator^(const TD128<Mode, Meta>& lhs, const TD128<Mode, Meta>& rhs) {
    return TD128<Mode, Meta>(lhs) ^= rhs;
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TD128<Mode, Meta> operator~(const TD128<Mode, Meta>& rhs) {
    return TD128<Mode, Meta>{bitcast<double>(~bitcast<std::uint64_t>(rhs.data[0])),
                             bitcast<double>(~bitcast<std::uint64_t>(rhs.data[1]))};
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TD128<Mode, Meta> operator-(const TD128<Mode, Meta>& v) {
    return TD128<Mode, Meta>{impl::negate(v.data[0], std::true_type{}), impl::negate(v.data[1], std::true_type{})};
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TD128<Mode, Meta> fma(const TD128<Mode, Meta>& a, const TD128<Mode, Meta>& b, const TD128<Mode, Meta>& c) {
    return TD128<Mode, Meta>{std::fma(a.data[0], b.data[0], c.data[0]), std::fma(a.data[1], b.data[1], c.data[1])};
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TD128<Mode, Meta> rcp(const TD128<Mode, Meta>& rhs) {
    return TD128<Mode, Meta>{1.0 / rhs.data[0], 1.0 / rhs.data[1]};
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TD128<Mode, Meta>(min)(const TD128<Mode, Meta>& lhs, const TD128<Mode, Meta>& rhs) {
    return TD128<Mode, Meta>{lhs.data[0] < rhs.data[0] ? lhs.data[0] : rhs.data[0],
                             lhs.data[1] < rhs.data[1] ? lhs.data[1] : rhs.data[1]};
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TD128<Mode, Meta>(max)(const TD128<Mode, Meta>& lhs, const TD128<Mode, Meta>& rhs) {
    return TD128<Mode, Meta>{lhs.data[0] > rhs.data[0] ? lhs.data[0] : rhs.data[0],
                             lhs.data[1] > rhs.data[1] ? lhs.data[1] : rhs.data[1]};
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TD128<Mode, Meta> abs(const TD128<Mode, Meta>& rhs) {
    return TD128<Mode, Meta>{impl::abs(rhs.data[0], std::true_type{}), impl::abs(rhs.data[1], std::true_type{})};
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TD128<Mode, Meta> andnot(const TD128<Mode, Meta>& lhs, const TD128<Mode, Meta>& rhs) {
    return ~lhs & rhs;
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TD128<Mode, Meta> rsqrt(const TD128<Mode, Meta>& rhs) {
    return TD128<Mode, Meta>{1.0 / std::sqrt(rhs.data[0]), 1.0 / std::sqrt(rhs.data[1])};
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TD128<Mode, Meta> select(const TD128<Mode, Meta>& condition,
                                      const TD128<Mode, Meta>& a,
                                      const TD128<Mode, Meta>& b) {
    return (condition & a) | andnot(condition, b);
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TD128<Mode, Meta> copysign(const TD128<Mode, Meta>& magnitude, const TD128<Mode, Meta>& sign) {
    return TD128<Mode, Meta>{impl::copysign(magnitude.data[0], sign.data[0]), impl::copysign(magnitude.data[1], sign.data[1])};
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TD128<Mode, Meta> sqrt(const TD128<Mode, Meta>& v) {
    return TD128<Mode, Meta>{std::sqrt(v.data[0]), std::sqrt(v.data[1])};
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TD128<Mode, Meta> sin(const TD128<Mode, Meta>& v) {
    return impl::apply(v, [](double x) { return std::sin(x); });
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TD128<Mode, Meta> cos(const TD128<Mode, Meta>& v) {
    return impl::apply(v, [](double x) { return std::cos(x); });
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TD128<Mode, Meta> asin(const TD128<Mode, Meta>& v) {
    return impl::apply(v, [](double x) { return std::asin(x); });
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TD128<Mode, Meta> acos(const TD128<Mode, Meta>& v) {
    return impl::apply(v, [](double x) { return std::acos(x); });
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TD128<Mode, Meta> atan2(const TD128<Mode, Meta>& y, const TD128<Mode, Meta>& x) {
    return impl::apply(y, x, [](double a, double b) { return std::atan2(a, b); });
}

using F32 = T32<float>;
using F32Fast = T32<float, FPModel::Fast>;
using I32 = T32<std::int32_t>;
using I32Fast = T32<std::int32_t, FPModel::Fast>;
using F128 = T128<float>;
using F128Fast = T128<float, FPModel::Fast>;
using F256 = fallback::T256<F128>;
using F256Fast = fallback::T256<F128Fast>;
// I128, the scalar integer lane vector, is T128<std::int32_t>: four 32-bit signed integer lanes beside the float vectors,
// for index and bit arithmetic next to float kernels (the SSE and NEON modules' TI128, the AVX module's TI256 under AVX2
// and the AVX-512 module's TI512 are its SIMD forms; composites as for the floats). Every form has the constructors,
// loads, stores, size(), alignment() and model(); +, -, sum() and abs() wrap around (two's complement) on every backend;
// the six comparisons give all-ones / all-zeros lanes; &, |, ^, ~, unary minus and andnot; convert<I128>(f) / convert<F128>(i)
// and bitcast<I128>(f) / bitcast<F128>(i) (Utils.h) to and from the float vector of the same width and FP model, of which
// the one-lane forms are I32 and F32 (T32<std::int32_t, Mode> and T32<float, Mode>), and convert<Mask<N>>(i) /
// convert<I128>(mask) as the floats'. The integer element has T128's arithmetic (+, -, *, / and unary minus), comparisons,
// bitwise operations, andnot, select, abs, min, max, transpose, sum, loads, stores and prefetch, and the conversions; fma, sqrt,
// rsqrt, copysign, rcp and the libm functions are the float element's only (std::enable_if on std::is_floating_point in their
// return types, the composites' on their halves' element), as no integer vector has them. The SIMD integer vectors have that
// surface except
// * and /: the SSE2 baseline has no 32-bit lane multiply (pmulld is SSE4.1) and no SIMD backend divides lanes.
using I128 = T128<std::int32_t>;
using I128Fast = T128<std::int32_t, FPModel::Fast>;
using I256 = fallback::T256<I128>;
using I256Fast = fallback::T256<I128Fast>;
using I512 = fallback::T512<I256>;
using I512Fast = fallback::T512<I256Fast>;
using D128 = TD128<>;
using D128Fast = TD128<FPModel::Fast>;
using D256 = fallback::T256<D128>;
using D256Fast = fallback::T256<D128Fast>;
using D512 = fallback::T512<D256>;
using D512Fast = fallback::T512<D256Fast>;
using fallback::abs;
using fallback::acos;
using fallback::andnot;
using fallback::asin;
using fallback::atan2;
using fallback::copysign;
using fallback::cos;
using fallback::fma;
using fallback::max;
using fallback::min;
using fallback::rcp;
using fallback::rsqrt;
using fallback::select;
using fallback::sin;
using fallback::sqrt;
using fallback::transpose;

}  // namespace scalar

namespace impl {

template<typename TVec>
struct LaneOf {
    using type = scalar::T32<typename TVec::value_type, TVec::model(), typename TVec::meta>;
};

// The element case of the float-to-integer convert, which the scalar vectors apply per lane: toward zero, and x86's
// "integer indefinite" INT32_MIN for NaN and for values whose truncation leaves the int32 range, so every backend's
// convert agrees with cvttps2dq. The range test is on the bits: |x| < 2^31 is the magnitude bits below 0x4F000000 (2^31
// as a float), which an infinity's and a NaN's are not, so no floating-point comparison, which a -ffinite-math-only
// build may fold, stands between a NaN and INT32_MIN.
template<>
struct Convert<std::int32_t, float> {
    static FORCE_INLINE std::int32_t convert(float source) {
        return (bitcast<std::uint32_t>(source) & 0x7FFFFFFFu) < 0x4F000000u ? static_cast<std::int32_t>(source)
                                                                            : std::int32_t{-2147483647 - 1};
    }
};

template<FPModel Mode, typename Meta>
struct Convert<scalar::T128<std::int32_t, Mode, Meta>, scalar::T128<float, Mode, Meta>> {
    static FORCE_INLINE scalar::T128<std::int32_t, Mode, Meta> convert(const scalar::T128<float, Mode, Meta>& source) {
        return scalar::T128<std::int32_t, Mode, Meta>{trimd::convert<std::int32_t>(source.data[0]),
                                                      trimd::convert<std::int32_t>(source.data[1]),
                                                      trimd::convert<std::int32_t>(source.data[2]),
                                                      trimd::convert<std::int32_t>(source.data[3])};
    }
};

template<FPModel Mode, typename Meta>
struct Convert<scalar::T128<float, Mode, Meta>, scalar::T128<std::int32_t, Mode, Meta>> {
    static FORCE_INLINE scalar::T128<float, Mode, Meta> convert(const scalar::T128<std::int32_t, Mode, Meta>& source) {
        return scalar::T128<float, Mode, Meta>{static_cast<float>(source.data[0]),
                                               static_cast<float>(source.data[1]),
                                               static_cast<float>(source.data[2]),
                                               static_cast<float>(source.data[3])};
    }
};

template<FPModel Mode, typename Meta>
struct Convert<scalar::T32<std::int32_t, Mode, Meta>, scalar::T32<float, Mode, Meta>> {
    static FORCE_INLINE scalar::T32<std::int32_t, Mode, Meta> convert(const scalar::T32<float, Mode, Meta>& source) {
        return scalar::T32<std::int32_t, Mode, Meta>{trimd::convert<std::int32_t>(source.data)};
    }
};

template<FPModel Mode, typename Meta>
struct Convert<scalar::T32<float, Mode, Meta>, scalar::T32<std::int32_t, Mode, Meta>> {
    static FORCE_INLINE scalar::T32<float, Mode, Meta> convert(const scalar::T32<std::int32_t, Mode, Meta>& source) {
        return scalar::T32<float, Mode, Meta>{static_cast<float>(source.data)};
    }
};

template<FPModel Mode, typename Meta>
struct Convert<Mask<4, Meta>, scalar::T128<float, Mode, Meta>> {
    static FORCE_INLINE Mask<4, Meta> convert(const scalar::T128<float, Mode, Meta>& source) {
        return Mask<4, Meta>{
            (bitcast<std::uint32_t>(source.data[0]) >> 31u) | ((bitcast<std::uint32_t>(source.data[1]) >> 31u) << 1u) |
            ((bitcast<std::uint32_t>(source.data[2]) >> 31u) << 2u) | ((bitcast<std::uint32_t>(source.data[3]) >> 31u) << 3u)};
    }
};

template<FPModel Mode, typename Meta>
struct Convert<scalar::T128<float, Mode, Meta>, Mask<4, Meta>> {
    static FORCE_INLINE scalar::T128<float, Mode, Meta> convert(const Mask<4, Meta>& source) {
        return scalar::T128<float, Mode, Meta>{bitcast<float>(0u - (source.data & 1u)),
                                               bitcast<float>(0u - ((source.data >> 1u) & 1u)),
                                               bitcast<float>(0u - ((source.data >> 2u) & 1u)),
                                               bitcast<float>(0u - ((source.data >> 3u) & 1u))};
    }
};

template<FPModel Mode, typename Meta>
struct Convert<Mask<1, Meta>, scalar::T32<float, Mode, Meta>> {
    static FORCE_INLINE Mask<1, Meta> convert(const scalar::T32<float, Mode, Meta>& source) {
        return Mask<1, Meta>{bitcast<std::uint32_t>(source.data) >> 31u};
    }
};

template<FPModel Mode, typename Meta>
struct Convert<scalar::T32<float, Mode, Meta>, Mask<1, Meta>> {
    static FORCE_INLINE scalar::T32<float, Mode, Meta> convert(const Mask<1, Meta>& source) {
        return scalar::T32<float, Mode, Meta>{bitcast<float>(0u - source.data)};
    }
};

template<FPModel Mode, typename Meta>
struct Convert<Mask<4, Meta>, scalar::T128<std::int32_t, Mode, Meta>> {
    static FORCE_INLINE Mask<4, Meta> convert(const scalar::T128<std::int32_t, Mode, Meta>& source) {
        return Mask<4, Meta>{
            (bitcast<std::uint32_t>(source.data[0]) >> 31u) | ((bitcast<std::uint32_t>(source.data[1]) >> 31u) << 1u) |
            ((bitcast<std::uint32_t>(source.data[2]) >> 31u) << 2u) | ((bitcast<std::uint32_t>(source.data[3]) >> 31u) << 3u)};
    }
};

template<FPModel Mode, typename Meta>
struct Convert<scalar::T128<std::int32_t, Mode, Meta>, Mask<4, Meta>> {
    static FORCE_INLINE scalar::T128<std::int32_t, Mode, Meta> convert(const Mask<4, Meta>& source) {
        return scalar::T128<std::int32_t, Mode, Meta>{bitcast<std::int32_t>(0u - (source.data & 1u)),
                                                      bitcast<std::int32_t>(0u - ((source.data >> 1u) & 1u)),
                                                      bitcast<std::int32_t>(0u - ((source.data >> 2u) & 1u)),
                                                      bitcast<std::int32_t>(0u - ((source.data >> 3u) & 1u))};
    }
};

template<FPModel Mode, typename Meta>
struct Convert<Mask<1, Meta>, scalar::T32<std::int32_t, Mode, Meta>> {
    static FORCE_INLINE Mask<1, Meta> convert(const scalar::T32<std::int32_t, Mode, Meta>& source) {
        return Mask<1, Meta>{bitcast<std::uint32_t>(source.data) >> 31u};
    }
};

template<FPModel Mode, typename Meta>
struct Convert<scalar::T32<std::int32_t, Mode, Meta>, Mask<1, Meta>> {
    static FORCE_INLINE scalar::T32<std::int32_t, Mode, Meta> convert(const Mask<1, Meta>& source) {
        return scalar::T32<std::int32_t, Mode, Meta>{bitcast<std::int32_t>(0u - source.data)};
    }
};

template<FPModel Mode, typename Meta>
struct Convert<Mask<2, Meta>, scalar::TD128<Mode, Meta>> {
    static FORCE_INLINE Mask<2, Meta> convert(const scalar::TD128<Mode, Meta>& source) {
        return Mask<2, Meta>{static_cast<std::uint32_t>((bitcast<std::uint64_t>(source.data[0]) >> 63u) |
                                                        ((bitcast<std::uint64_t>(source.data[1]) >> 63u) << 1u))};
    }
};

template<FPModel Mode, typename Meta>
struct Convert<scalar::TD128<Mode, Meta>, Mask<2, Meta>> {
    static FORCE_INLINE scalar::TD128<Mode, Meta> convert(const Mask<2, Meta>& source) {
        return scalar::TD128<Mode, Meta>{bitcast<double>(std::uint64_t{0u} - (source.data & 1u)),
                                         bitcast<double>(std::uint64_t{0u} - ((source.data >> 1u) & 1u))};
    }
};

}  // namespace impl

}  // namespace trimd
