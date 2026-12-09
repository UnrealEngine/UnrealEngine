// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "trimd/Macros.h"
#include "trimd/Platform.h"

TRIMD_IGNORE_STDLIB_WARNINGS_PUSH
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <type_traits>
TRIMD_IGNORE_STDLIB_WARNINGS_POP

// What no one tier owns: bitcast, convert and the impl::Convert / impl::LaneOf traits each tier specializes, Mask, and
// the helpers that hold nothing of one tier's (the lane count tag, the unaligned register, the optimizer boundary,
// apply, the integer lane's sum). What is one tier's alone lives in that tier's header.
namespace trimd {

template<typename TTarget, typename TSource>
FORCE_INLINE TTarget TRIMD_VECTORCALL bitcast(TSource source) {
    static_assert(sizeof(TTarget) == sizeof(TSource), "Target and source must be of equal size.");
    TTarget target;
    // Through void*: a vector type is trivially copyable but has constructors, which GCC's -Wclass-memaccess objects to.
    std::memcpy(static_cast<void*>(&target), &source, sizeof(TSource));
    return target;
}

namespace impl {

#if defined(TRIMD_HAS_UNALIGNED_REGISTERS)
// A vector's data under TRIMD_HAS_UNALIGNED_REGISTERS: the register as 32-bit words at std::uint32_t's alignment, loaded
// and stored whole by every operation.
template<typename TRegister>
struct UnalignedRegister {
    std::uint32_t words[sizeof(TRegister) / sizeof(std::uint32_t)];

    UnalignedRegister() = default;

    FORCE_INLINE UnalignedRegister(TRegister value) {
        std::memcpy(words, &value, sizeof(TRegister));
    }

    FORCE_INLINE operator TRegister() const {
        TRegister value;
        std::memcpy(&value, words, sizeof(TRegister));
        return value;
    }
};
#endif

// A vector's lane count as an overload tag: the members its one-lane form spells differently take it.
template<std::size_t N>
using LaneCount = std::integral_constant<std::size_t, N>;

// `value` through an optimizer boundary on MSVC, which models a masked store instruction (vmaskmovps, vpmaskmovd, the
// k-masked moves) as a definition of its whole destination: to its optimizer the clear lanes' earlier store is dead,
// deleted or its local's stack slot handed to another local (TestMeta's sameLoadsAndStores at /arch:AVX2 fails without
// this), and a compiler fence does not reach that analysis. A destination stored in and read back from a volatile local
// is a pointer it cannot trace, so no store before the masked one is dead to it; other compilers take the value as it is.
template<typename T>
FORCE_INLINE T opaque(T value) {
#if defined(_MSC_VER) && !defined(__clang__)
    T volatile hidden = value;
    return hidden;
#else
    return value;
#endif
}

// The trait behind `trimd::LaneOf`: each module declares, beside the vector types it defines, which one-lane type is
// theirs; the scalar lane (Scalar.h) is the default.
template<typename TVec>
struct LaneOf;

// The trait behind `trimd::convert`: each module declares, beside the vector types it defines, the conversions between
// them as specializations whose static `convert` makes the target from the source.
template<typename TTarget, typename TSource>
struct Convert;

// An integer lane's sum wraps around in two's complement, through the unsigned arithmetic (the signed one leaves
// overflow undefined). A float lane's is its own +, spelled at the vectors.
template<typename T>
FORCE_INLINE T add(T lhs, T rhs) {
    using Bits = typename std::make_unsigned<T>::type;
    return bitcast<T>(bitcast<Bits>(lhs) + bitcast<Bits>(rhs));
}

// `f` applied to every element, of one vector or of two element by element. The loops stay loops: MSVC's vectorizer
// would otherwise call its vector library for a run of libm calls, whose results differ from the libm's in the last
// bit and between vector widths, and Clang, with the loops unrolled into one block, merges a sin and a cos of the same
// element into one sincos call (Apple's __sincosf_stret, which differs from cosf in the last bit for some values).
template<typename TVec, typename F>
FORCE_INLINE TVec apply(const TVec& v, F f) {
    alignas(TVec::alignment()) typename TVec::value_type values[TVec::size()];
    v.alignedStore(values);
#if defined(_MSC_VER) && !defined(__clang__)
    #pragma loop(no_vector)
#elif defined(__clang__)
    #pragma clang loop vectorize(disable) unroll(disable)
#endif
    for (std::size_t i = 0ul; i < TVec::size(); ++i) {
        values[i] = f(values[i]);
    }
    return TVec::fromAlignedSource(values);
}

template<typename TVec, typename F>
FORCE_INLINE TVec apply(const TVec& a, const TVec& b, F f) {
    alignas(TVec::alignment()) typename TVec::value_type as[TVec::size()];
    alignas(TVec::alignment()) typename TVec::value_type bs[TVec::size()];
    a.alignedStore(as);
    b.alignedStore(bs);
#if defined(_MSC_VER) && !defined(__clang__)
    #pragma loop(no_vector)
#elif defined(__clang__)
    #pragma clang loop vectorize(disable) unroll(disable)
#endif
    for (std::size_t i = 0ul; i < TVec::size(); ++i) {
        as[i] = f(as[i], bs[i]);
    }
    return TVec::fromAlignedSource(as);
}

}  // namespace impl

// Mask<N>: one bit per lane of an N-lane vector, bit i for lane i, in a plain integer whose bits above lane N - 1 are
// clear. convert<Mask<N>>(v) reads the sign bit of each lane of the float, double or integer vector v, of any value and not only
// of the all-ones / all-zeros lanes the comparisons give; convert<TVec>(mask) gives the all-ones lane where the bit is
// set and the zero lane where it is clear. The same type on every backend.
// Every vector's `alignedStore(dest, mask)` and `unalignedStore(dest, mask)` take the Mask of the vector's lane count
// and Meta beside the unmasked store's destination, `size()` elements long and, as every store's, never overlapping the
// vector's own storage (the scalar tiers' `data`), and write the lanes whose bit is set alone: a clear lane's memory is
// neither read nor written, so another thread may be writing it meanwhile (a load-select-store of the whole vector
// would hand it the value it loaded). The half-float and the double vectors' float destinations
// convert as the unmasked forms do, every lane of the register, so a clear lane's value raises the same floating-point
// status flags the unmasked store would; TRiMD promises nothing about those flags and runs under no unmasked exception.
// AVX-512's k-masked stores are one instruction; the AVX vectors store their set lanes one by one out of each 128-bit
// half unless TRIMD_ENABLE_AVX_MASKED_STORE_INSTRUCTION puts them through vmaskmovps / vmaskmovpd / vpmaskmovd, one
// instruction on Intel cores and microcoded on AMD's at two to four times a blend's cost; every other tier stores the
// set lanes one by one: SSE's byte-masked maskmovdqu is a non-temporal store, which evicts the destination's line and
// orders only under sfence, and no set below AVX-512BW stores 16-bit lanes under a mask.
template<std::size_t N, typename Meta = void>
struct Mask {
    static_assert(N >= 1u && N <= 16u, "Lane vectors have 1 to 16 lanes.");

    using meta = Meta;

    std::uint32_t data;

    constexpr FORCE_INLINE Mask() :
        data{0u} {
    }

    constexpr explicit FORCE_INLINE Mask(std::uint32_t bits) :
        data{bits & ((1u << N) - 1u)} {
    }

    static constexpr FORCE_INLINE std::size_t size() {
        return N;
    }

    constexpr FORCE_INLINE bool any() const {
        return data != 0u;
    }

    constexpr FORCE_INLINE bool all() const {
        return data == (1u << N) - 1u;
    }

    constexpr FORCE_INLINE bool test(std::size_t lane) const {
        return ((data >> lane) & 1u) != 0u;
    }
};

// convert<TTarget>(source) converts by value where bitcast<TTarget>(source) keeps the bits; both name the result type at
// the call. Between a float vector and the integer vector of its width and FP model (each SIMD module overloads bitcast
// for that pair, the composites forward it to their halves, the scalar vectors take the form above): to the integer vector toward
// zero, with x86's INT32_MIN for NaN and for values whose truncation leaves the int32 range, on every backend; to the float
// vector in the current rounding mode (nearest-even by default), as the scalar static_cast<float>(int) and the float
// tiers' arithmetic round. Between a float or double vector and the Mask of its lane count: see Mask.
template<typename TTarget, typename TSource>
FORCE_INLINE TTarget convert(TSource source) {
    return impl::Convert<TTarget, TSource>::convert(source);
}

}  // namespace trimd
