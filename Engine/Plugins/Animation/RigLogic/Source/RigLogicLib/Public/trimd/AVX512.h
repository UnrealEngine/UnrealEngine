// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#ifdef TRIMD_ENABLE_AVX512
    #if !defined(TRIMD_ENABLE_AVX)
        #error "AVX-512 sits on AVX: TRIMD_ENABLE_AVX512 requires TRIMD_ENABLE_AVX."
    #endif
    #include "trimd/AVX.h"
    #include "trimd/FPModel.h"
    #include "trimd/Macros.h"
    #include "trimd/Platform.h"
    #include "trimd/SSE.h"
    #include "trimd/Shim.h"
    #include "trimd/Utils.h"

    #include <immintrin.h>

    #if defined(_MSC_VER) && !defined(__clang__) && _MSC_VER <= 1900
        #error "TRIMD_ENABLE_AVX512 is not built under VS2015: its cl has no AVX-512 intrinsics."
    #endif

TRIMD_IGNORE_TRUNCATED_CONSTANT_PUSH

namespace trimd {

namespace avx512 {

// See note at the top of trimd/AVX.h. TF512 mirrors avx::TF256 but holds a 16-lane
// `__m512` register. Templated on FPModel for symbol-mangling; both instantiations
// share the source body. Codegen difference between Precise and Fast arms comes
// from the TU's compile flags (typically `/arch:AVX512 /fp:fast` on MSVC or
// `-mavx512f -mavx512cd -mavx512bw -mavx512dq -mavx512vl -ffp-contract=fast` on Clang/GCC for the Fast arm).
template<FPModel Mode = FPModel::Precise, typename Meta = void>
struct TF512 {
    using value_type = float;
    using meta = Meta;

    #if defined(TRIMD_HAS_UNALIGNED_REGISTERS)
    impl::UnalignedRegister<__m512> data;
    #else
    __m512 data;
    #endif

    FORCE_INLINE TF512() :
        data{_mm512_setzero_ps()} {
    }

    FORCE_INLINE explicit TF512(__m512 value) :
        data{value} {
    }

    FORCE_INLINE explicit TF512(float value) :
        TF512{_mm512_set1_ps(value)} {
    }

    FORCE_INLINE TF512(float v1,
                       float v2,
                       float v3,
                       float v4,
                       float v5,
                       float v6,
                       float v7,
                       float v8,
                       float v9,
                       float v10,
                       float v11,
                       float v12,
                       float v13,
                       float v14,
                       float v15,
                       float v16) :
        data{_mm512_set_ps(v16, v15, v14, v13, v12, v11, v10, v9, v8, v7, v6, v5, v4, v3, v2, v1)} {
    }

    // Elements 0-7 from lo and 8-15 from hi, as fallback::T512{lo, hi} takes its halves: F512{lo, hi} in every TU
    // (through the 64-bit insert: insertf32x8 is AVX-512DQ).
    FORCE_INLINE TF512(const avx::TF256<Mode, Meta>& lo, const avx::TF256<Mode, Meta>& hi) :
        data{_mm512_castpd_ps(
            _mm512_insertf64x4(_mm512_castps_pd(_mm512_castps256_ps512(lo.data)), _mm256_castps_pd(hi.data), 1))} {
    }

    static FORCE_INLINE TF512 fromAlignedSource(const float* source) {
        return TF512{_mm512_load_ps(source)};
    }

    static FORCE_INLINE TF512 fromUnalignedSource(const float* source) {
        return TF512{_mm512_loadu_ps(source)};
    }

    static FORCE_INLINE TF512 loadSingleValue(const float* source) {
        // Mask all-zero except lane 0; AVX-512 mask-load fills others with 0.
        return TF512{_mm512_maskz_loadu_ps(__mmask16{1u}, source)};
    }

    #ifdef TRIMD_ENABLE_F16C
    static TF512 fromAlignedSource(const std::uint16_t* source);
    static TF512 fromUnalignedSource(const std::uint16_t* source);
    static TF512 loadSingleValue(const std::uint16_t* source);
    #endif  // TRIMD_ENABLE_F16C

    template<typename T>
    static FORCE_INLINE void prefetchT0(const T* source) {
        TRIMD_IGNORE_OLD_STYLE_CAST_PUSH
        _mm_prefetch(reinterpret_cast<const char*>(source), _MM_HINT_T0);
        TRIMD_IGNORE_OLD_STYLE_CAST_POP
    }

    template<typename T>
    static FORCE_INLINE void prefetchT1(const T* source) {
        TRIMD_IGNORE_OLD_STYLE_CAST_PUSH
        _mm_prefetch(reinterpret_cast<const char*>(source), _MM_HINT_T1);
        TRIMD_IGNORE_OLD_STYLE_CAST_POP
    }

    template<typename T>
    static FORCE_INLINE void prefetchT2(const T* source) {
        TRIMD_IGNORE_OLD_STYLE_CAST_PUSH
        _mm_prefetch(reinterpret_cast<const char*>(source), _MM_HINT_T2);
        TRIMD_IGNORE_OLD_STYLE_CAST_POP
    }

    template<typename T>
    static FORCE_INLINE void prefetchNTA(const T* source) {
        TRIMD_IGNORE_OLD_STYLE_CAST_PUSH
        _mm_prefetch(reinterpret_cast<const char*>(source), _MM_HINT_NTA);
        TRIMD_IGNORE_OLD_STYLE_CAST_POP
    }

    FORCE_INLINE void alignedLoad(const float* source) {
        data = _mm512_load_ps(source);
    }

    FORCE_INLINE void unalignedLoad(const float* source) {
        data = _mm512_loadu_ps(source);
    }

    FORCE_INLINE void alignedStore(float* dest) const {
        _mm512_store_ps(dest, data);
    }

    FORCE_INLINE void unalignedStore(float* dest) const {
        _mm512_storeu_ps(dest, data);
    }

    FORCE_INLINE void alignedStore(float* dest, const Mask<16, Meta>& mask) const {
        _mm512_mask_store_ps(impl::opaque(dest), static_cast<__mmask16>(mask.data), data);
    }

    FORCE_INLINE void unalignedStore(float* dest, const Mask<16, Meta>& mask) const {
        _mm512_mask_storeu_ps(impl::opaque(dest), static_cast<__mmask16>(mask.data), data);
    }

    #ifdef TRIMD_ENABLE_F16C
    void alignedLoad(const std::uint16_t* source);
    void unalignedLoad(const std::uint16_t* source);
    void alignedStore(std::uint16_t* dest) const;
    void unalignedStore(std::uint16_t* dest) const;
    void alignedStore(std::uint16_t* dest, const Mask<16, Meta>& mask) const;
    void unalignedStore(std::uint16_t* dest, const Mask<16, Meta>& mask) const;
    #endif  // TRIMD_ENABLE_F16C

    // Lane i with lane i + 8, then avx::TF256's tree. No _mm512_reduce_add_ps: its order is the compiler's (VS 2017 adds
    // the quarters crosswise), and GCC before 7 has none.
    FORCE_INLINE float sum() const {
        const __m256 upper = _mm256_castpd_ps(_mm512_extractf64x4_pd(_mm512_castps_pd(data), 1));
        return avx::TF256<Mode, Meta>{_mm256_add_ps(_mm512_castps512_ps256(data), upper)}.sum();
    }

    FORCE_INLINE TF512& operator+=(const TF512& rhs) {
        data = _mm512_add_ps(data, rhs.data);
        return *this;
    }

    FORCE_INLINE TF512& operator-=(const TF512& rhs) {
        data = _mm512_sub_ps(data, rhs.data);
        return *this;
    }

    FORCE_INLINE TF512& operator*=(const TF512& rhs) {
        data = _mm512_mul_ps(data, rhs.data);
        return *this;
    }

    // Under TRIMD_ENABLE_FAST_DIVISION the reciprocal estimate refined by one Newton-Raphson step
    // (about 28 significant bits from vrcp14ps's 14) multiplies instead of the IEEE quotient.
    FORCE_INLINE TF512& operator/=(const TF512& rhs) {
    #ifdef TRIMD_ENABLE_FAST_DIVISION
        const __m512 reciprocal0 = _mm512_rcp14_ps(rhs.data);
        const __m512 reciprocal1 =
            _mm512_mul_ps(reciprocal0, _mm512_sub_ps(_mm512_set1_ps(2.0f), _mm512_mul_ps(rhs.data, reciprocal0)));
        data = _mm512_mul_ps(data, reciprocal1);
    #else
        data = _mm512_div_ps(data, rhs.data);
    #endif  // TRIMD_ENABLE_FAST_DIVISION
        return *this;
    }

    // The integer-typed AVX-512F forms (`*_si512`) stand for the `*_ps` ones, which are AVX-512DQ; the casts emit nothing.
    FORCE_INLINE TF512& operator&=(const TF512& rhs) {
    #if defined(TRIMD_HAS_MISCOMPILED_BROADCAST_BIT_OPERATIONS)
        data = _mm512_castsi512_ps(
            _mm512_maskz_and_epi32(static_cast<__mmask16>(0xFFFFu), _mm512_castps_si512(data), _mm512_castps_si512(rhs.data)));
    #else
        data = _mm512_castsi512_ps(_mm512_and_si512(_mm512_castps_si512(data), _mm512_castps_si512(rhs.data)));
    #endif
        return *this;
    }

    FORCE_INLINE TF512& operator|=(const TF512& rhs) {
    #if defined(TRIMD_HAS_MISCOMPILED_BROADCAST_BIT_OPERATIONS)
        data = _mm512_castsi512_ps(
            _mm512_maskz_or_epi32(static_cast<__mmask16>(0xFFFFu), _mm512_castps_si512(data), _mm512_castps_si512(rhs.data)));
    #else
        data = _mm512_castsi512_ps(_mm512_or_si512(_mm512_castps_si512(data), _mm512_castps_si512(rhs.data)));
    #endif
        return *this;
    }

    FORCE_INLINE TF512& operator^=(const TF512& rhs) {
    #if defined(TRIMD_HAS_MISCOMPILED_BROADCAST_BIT_OPERATIONS)
        data = _mm512_castsi512_ps(
            _mm512_maskz_xor_epi32(static_cast<__mmask16>(0xFFFFu), _mm512_castps_si512(data), _mm512_castps_si512(rhs.data)));
    #else
        data = _mm512_castsi512_ps(_mm512_xor_si512(_mm512_castps_si512(data), _mm512_castps_si512(rhs.data)));
    #endif
        return *this;
    }

    static constexpr FORCE_INLINE std::size_t size() {
        return sizeof(__m512) / sizeof(float);
    }

    static constexpr FORCE_INLINE std::size_t alignment() {
        return alignof(__m512);
    }

    static constexpr FORCE_INLINE FPModel model() {
        return Mode;
    }
};

// The Precise arm.
using F512 = TF512<FPModel::Precise>;

// Explicit Fast-arm alias used by the Fast kernel TUs and the runtime dispatcher.
using F512Fast = TF512<FPModel::Fast>;

    #ifdef TRIMD_ENABLE_F16C

template<FPModel Mode, typename Meta>
FORCE_INLINE TF512<Mode, Meta> TF512<Mode, Meta>::fromAlignedSource(const std::uint16_t* source) {
    return TF512<Mode, Meta>{_mm512_cvtph_ps(_mm256_load_si256(reinterpret_cast<const __m256i*>(source)))};
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TF512<Mode, Meta> TF512<Mode, Meta>::fromUnalignedSource(const std::uint16_t* source) {
    return TF512<Mode, Meta>{_mm512_cvtph_ps(_mm256_loadu_si256(reinterpret_cast<const __m256i*>(source)))};
}

// Lanes 1-15 are zero, as the float form's mask guarantees; a bare 128 -> 256 cast leaves 8-15 undefined.
template<FPModel Mode, typename Meta>
FORCE_INLINE TF512<Mode, Meta> TF512<Mode, Meta>::loadSingleValue(const std::uint16_t* source) {
    return TF512<Mode, Meta>{_mm512_cvtph_ps(_mm256_inserti128_si256(_mm256_setzero_si256(), _mm_loadu_si16(source), 0))};
}

template<FPModel Mode, typename Meta>
FORCE_INLINE void TF512<Mode, Meta>::alignedLoad(const std::uint16_t* source) {
    data = _mm512_cvtph_ps(_mm256_load_si256(reinterpret_cast<const __m256i*>(source)));
}

template<FPModel Mode, typename Meta>
FORCE_INLINE void TF512<Mode, Meta>::unalignedLoad(const std::uint16_t* source) {
    data = _mm512_cvtph_ps(_mm256_loadu_si256(reinterpret_cast<const __m256i*>(source)));
}

template<FPModel Mode, typename Meta>
FORCE_INLINE void TF512<Mode, Meta>::alignedStore(std::uint16_t* dest) const {
    TRIMD_IGNORE_OLD_STYLE_CAST_PUSH
    TRIMD_IGNORE_USELESS_CAST_PUSH
    TRIMD_IGNORE_SIGN_CONVERSION_PUSH
    _mm256_store_si256(reinterpret_cast<__m256i*>(dest), _mm512_cvtps_ph(data, _MM_FROUND_CUR_DIRECTION));
    TRIMD_IGNORE_SIGN_CONVERSION_POP
    TRIMD_IGNORE_USELESS_CAST_POP
    TRIMD_IGNORE_OLD_STYLE_CAST_POP
}

template<FPModel Mode, typename Meta>
FORCE_INLINE void TF512<Mode, Meta>::unalignedStore(std::uint16_t* dest) const {
    TRIMD_IGNORE_OLD_STYLE_CAST_PUSH
    TRIMD_IGNORE_USELESS_CAST_PUSH
    TRIMD_IGNORE_SIGN_CONVERSION_PUSH
    _mm256_storeu_si256(reinterpret_cast<__m256i*>(dest), _mm512_cvtps_ph(data, _MM_FROUND_CUR_DIRECTION));
    TRIMD_IGNORE_SIGN_CONVERSION_POP
    TRIMD_IGNORE_USELESS_CAST_POP
    TRIMD_IGNORE_OLD_STYLE_CAST_POP
}

// Each 128-bit quarter converts and stores its own four halves (no masked 16-bit store below AVX-512BW).
template<FPModel Mode, typename Meta>
FORCE_INLINE void TF512<Mode, Meta>::alignedStore(std::uint16_t* dest, const Mask<16, Meta>& mask) const {
    sse::TF128<Mode, 4, Meta>{_mm512_castps512_ps128(data)}.alignedStore(dest, Mask<4, Meta>{mask.data});
    sse::TF128<Mode, 4, Meta>{_mm512_extractf32x4_ps(data, 1)}.alignedStore(dest + 4, Mask<4, Meta>{mask.data >> 4u});
    sse::TF128<Mode, 4, Meta>{_mm512_extractf32x4_ps(data, 2)}.alignedStore(dest + 8, Mask<4, Meta>{mask.data >> 8u});
    sse::TF128<Mode, 4, Meta>{_mm512_extractf32x4_ps(data, 3)}.alignedStore(dest + 12, Mask<4, Meta>{mask.data >> 12u});
}

template<FPModel Mode, typename Meta>
FORCE_INLINE void TF512<Mode, Meta>::unalignedStore(std::uint16_t* dest, const Mask<16, Meta>& mask) const {
    alignedStore(dest, mask);
}

    #endif  // TRIMD_ENABLE_F16C

template<FPModel Mode, typename Meta>
FORCE_INLINE TF512<Mode, Meta> operator==(const TF512<Mode, Meta>& lhs, const TF512<Mode, Meta>& rhs) {
    return convert<TF512<Mode, Meta>>(Mask<16, Meta>{_mm512_cmp_ps_mask(lhs.data, rhs.data, _CMP_EQ_OQ)});
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TF512<Mode, Meta> operator!=(const TF512<Mode, Meta>& lhs, const TF512<Mode, Meta>& rhs) {
    return convert<TF512<Mode, Meta>>(Mask<16, Meta>{_mm512_cmp_ps_mask(lhs.data, rhs.data, _CMP_NEQ_UQ)});
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TF512<Mode, Meta> operator<(const TF512<Mode, Meta>& lhs, const TF512<Mode, Meta>& rhs) {
    return convert<TF512<Mode, Meta>>(Mask<16, Meta>{_mm512_cmp_ps_mask(lhs.data, rhs.data, _CMP_LT_OQ)});
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TF512<Mode, Meta> operator<=(const TF512<Mode, Meta>& lhs, const TF512<Mode, Meta>& rhs) {
    return convert<TF512<Mode, Meta>>(Mask<16, Meta>{_mm512_cmp_ps_mask(lhs.data, rhs.data, _CMP_LE_OQ)});
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TF512<Mode, Meta> operator>(const TF512<Mode, Meta>& lhs, const TF512<Mode, Meta>& rhs) {
    return convert<TF512<Mode, Meta>>(Mask<16, Meta>{_mm512_cmp_ps_mask(lhs.data, rhs.data, _CMP_GT_OQ)});
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TF512<Mode, Meta> operator>=(const TF512<Mode, Meta>& lhs, const TF512<Mode, Meta>& rhs) {
    return convert<TF512<Mode, Meta>>(Mask<16, Meta>{_mm512_cmp_ps_mask(lhs.data, rhs.data, _CMP_GE_OQ)});
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TF512<Mode, Meta> operator+(const TF512<Mode, Meta>& lhs, const TF512<Mode, Meta>& rhs) {
    return TF512<Mode, Meta>(lhs) += rhs;
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TF512<Mode, Meta> operator-(const TF512<Mode, Meta>& lhs, const TF512<Mode, Meta>& rhs) {
    return TF512<Mode, Meta>(lhs) -= rhs;
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TF512<Mode, Meta> operator*(const TF512<Mode, Meta>& lhs, const TF512<Mode, Meta>& rhs) {
    return TF512<Mode, Meta>(lhs) *= rhs;
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TF512<Mode, Meta> operator/(const TF512<Mode, Meta>& lhs, const TF512<Mode, Meta>& rhs) {
    return TF512<Mode, Meta>(lhs) /= rhs;
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TF512<Mode, Meta> operator&(const TF512<Mode, Meta>& lhs, const TF512<Mode, Meta>& rhs) {
    return TF512<Mode, Meta>(lhs) &= rhs;
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TF512<Mode, Meta> operator|(const TF512<Mode, Meta>& lhs, const TF512<Mode, Meta>& rhs) {
    return TF512<Mode, Meta>(lhs) |= rhs;
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TF512<Mode, Meta> operator^(const TF512<Mode, Meta>& lhs, const TF512<Mode, Meta>& rhs) {
    return TF512<Mode, Meta>(lhs) ^= rhs;
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TF512<Mode, Meta> operator~(const TF512<Mode, Meta>& rhs) {
    TF512<Mode, Meta> result{_mm512_castsi512_ps(_mm512_set1_epi32(-1))};
    return (result ^= rhs);
}

    // AVX-512F has fmadd in the base ISA, so this branch is always available when the
    // TU is compiled with /arch:AVX512 (MSVC) / -mavx512f (Clang/GCC). We still gate
    // it on TRIMD_ENABLE_FMA to keep the cross-ISA contract consistent.
    #ifdef TRIMD_ENABLE_FMA
template<FPModel Mode, typename Meta>
FORCE_INLINE TF512<Mode, Meta> fma(const TF512<Mode, Meta>& a, const TF512<Mode, Meta>& b, const TF512<Mode, Meta>& c) {
    return TF512<Mode, Meta>{_mm512_fmadd_ps(a.data, b.data, c.data)};
}
    #else
template<FPModel Mode, typename Meta>
FORCE_INLINE TF512<Mode, Meta> fma(const TF512<Mode, Meta>& a, const TF512<Mode, Meta>& b, const TF512<Mode, Meta>& c) {
    return TF512<Mode, Meta>{_mm512_add_ps(_mm512_mul_ps(a.data, b.data), c.data)};
}
    #endif

// rcp, min, max: see trimd/Scalar.h.
template<FPModel Mode, typename Meta>
FORCE_INLINE TF512<Mode, Meta> rcp(const TF512<Mode, Meta>& rhs) {
    return TF512<Mode, Meta>{_mm512_rcp14_ps(rhs.data)};
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TF512<Mode, Meta>(min)(const TF512<Mode, Meta>& lhs, const TF512<Mode, Meta>& rhs) {
    return TF512<Mode, Meta>{_mm512_min_ps(lhs.data, rhs.data)};
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TF512<Mode, Meta>(max)(const TF512<Mode, Meta>& lhs, const TF512<Mode, Meta>& rhs) {
    return TF512<Mode, Meta>{_mm512_max_ps(lhs.data, rhs.data)};
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TF512<Mode, Meta> abs(const TF512<Mode, Meta>& rhs) {
    // AND with sign-bit-cleared mask. Go through the integer AVX-512F variant
    // (_mm512_and_si512) - _mm512_and_ps would require AVX-512DQ.
    const __m512i ABSMASK = _mm512_set1_epi32(~(1 << 31));
    return TF512<Mode, Meta>{_mm512_castsi512_ps(_mm512_and_si512(ABSMASK, _mm512_castps_si512(rhs.data)))};
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TF512<Mode, Meta> andnot(const TF512<Mode, Meta>& lhs, const TF512<Mode, Meta>& rhs) {
    // _mm512_andnot_ps requires AVX-512DQ; the integer variant is AVX-512F.
    return TF512<Mode, Meta>{
        _mm512_castsi512_ps(_mm512_andnot_si512(_mm512_castps_si512(lhs.data), _mm512_castps_si512(rhs.data)))};
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TF512<Mode, Meta> rsqrt(const TF512<Mode, Meta>& rhs) {
    #ifndef TRIMD_ENABLE_FAST_INVERSE_SQRT
    // AVX-512F's _mm512_rsqrt14_ps gives ~14-bit relative precision, the closest
    // analog to AVX's _mm256_rsqrt_ps.
    return TF512<Mode, Meta>{_mm512_rsqrt14_ps(rhs.data)};
    #else
    // Quake-style fast inverse square root: bit-cast, magic-constant subtract,
    // one Newton-Raphson refinement. Pattern mirrors avx::rsqrt's else branch.
    const __m512i shifted = _mm512_srli_epi32(_mm512_castps_si512(rhs.data), 1);
    const __m512i subtracted = _mm512_sub_epi32(_mm512_set1_epi32(0x5f1ffff9), shifted);
    TF512<Mode, Meta> result{_mm512_castsi512_ps(subtracted)};
    result *= TF512<Mode, Meta>{0.703952253f} * (TF512<Mode, Meta>{2.38924456f} - rhs * result * result);
    return result;
    #endif  // TRIMD_ENABLE_FAST_INVERSE_SQRT
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TF512<Mode, Meta> select(const TF512<Mode, Meta>& condition,
                                      const TF512<Mode, Meta>& a,
                                      const TF512<Mode, Meta>& b) {
    return (condition & a) | andnot(condition, b);
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TF512<Mode, Meta> copysign(const TF512<Mode, Meta>& magnitude, const TF512<Mode, Meta>& sign) {
    return select(TF512<Mode, Meta>{-0.0f}, sign, magnitude);
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TF512<Mode, Meta> sqrt(const TF512<Mode, Meta>& v) {
    return TF512<Mode, Meta>{_mm512_sqrt_ps(v.data)};
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TF512<Mode, Meta> operator-(const TF512<Mode, Meta>& v) {
    return v ^ TF512<Mode, Meta>{-0.0f};
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TF512<Mode, Meta> sin(const TF512<Mode, Meta>& v) {
    return impl::apply(v, [](float x) { return std::sin(x); });
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TF512<Mode, Meta> cos(const TF512<Mode, Meta>& v) {
    return impl::apply(v, [](float x) { return std::cos(x); });
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TF512<Mode, Meta> asin(const TF512<Mode, Meta>& v) {
    return impl::apply(v, [](float x) { return std::asin(x); });
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TF512<Mode, Meta> acos(const TF512<Mode, Meta>& v) {
    return impl::apply(v, [](float x) { return std::acos(x); });
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TF512<Mode, Meta> atan2(const TF512<Mode, Meta>& y, const TF512<Mode, Meta>& x) {
    return impl::apply(y, x, [](float a, float b) { return std::atan2(a, b); });
}

// TD512, the double lane vector (see trimd/Scalar.h). The bitwise forms go through the integer instructions (the double
// ones are AVX512DQ) and the comparisons produce a k-mask, widened to all-ones lanes as convert<TD512>(Mask<8>).
template<FPModel Mode = FPModel::Precise, typename Meta = void>
struct TD512 {
    using value_type = double;
    using meta = Meta;

    #if defined(TRIMD_HAS_UNALIGNED_REGISTERS)
    impl::UnalignedRegister<__m512d> data;
    #else
    __m512d data;
    #endif

    FORCE_INLINE TD512() :
        data{_mm512_setzero_pd()} {
    }

    explicit FORCE_INLINE TD512(__m512d value) :
        data{value} {
    }

    explicit FORCE_INLINE TD512(double value) :
        data{_mm512_set1_pd(value)} {
    }

    FORCE_INLINE TD512(double v1, double v2, double v3, double v4, double v5, double v6, double v7, double v8) :
        data{_mm512_set_pd(v8, v7, v6, v5, v4, v3, v2, v1)} {
    }

    // Elements 0-3 from lo and 4-7 from hi, as fallback::T512{lo, hi} takes its halves: D512{lo, hi} in every TU.
    FORCE_INLINE TD512(const avx::TD256<Mode, Meta>& lo, const avx::TD256<Mode, Meta>& hi) :
        data{_mm512_insertf64x4(_mm512_castpd256_pd512(lo.data), hi.data, 1)} {
    }

    static FORCE_INLINE TD512 fromAlignedSource(const double* source) {
        return TD512{_mm512_load_pd(source)};
    }

    static FORCE_INLINE TD512 fromUnalignedSource(const double* source) {
        return TD512{_mm512_loadu_pd(source)};
    }

    static FORCE_INLINE TD512 fromUnalignedSource(const float* source) {
        return TD512{_mm512_cvtps_pd(_mm256_loadu_ps(source))};
    }

    static FORCE_INLINE TD512 loadSingleValue(const double* source) {
        return TD512{_mm512_maskz_loadu_pd(__mmask8{1u}, source)};
    }

    FORCE_INLINE void alignedLoad(const double* source) {
        data = _mm512_load_pd(source);
    }

    FORCE_INLINE void unalignedLoad(const double* source) {
        data = _mm512_loadu_pd(source);
    }

    FORCE_INLINE void alignedStore(double* dest) const {
        _mm512_store_pd(dest, data);
    }

    FORCE_INLINE void unalignedStore(double* dest) const {
        _mm512_storeu_pd(dest, data);
    }

    FORCE_INLINE void unalignedStore(float* dest) const {
        _mm256_storeu_ps(dest, _mm512_cvtpd_ps(data));
    }

    FORCE_INLINE void alignedStore(double* dest, const Mask<8, Meta>& mask) const {
        _mm512_mask_store_pd(impl::opaque(dest), static_cast<__mmask8>(mask.data), data);
    }

    FORCE_INLINE void unalignedStore(double* dest, const Mask<8, Meta>& mask) const {
        _mm512_mask_storeu_pd(impl::opaque(dest), static_cast<__mmask8>(mask.data), data);
    }

    // The eight narrowed floats under vmaskmovps (the 256-bit k-masked store is AVX-512VL), its lane mask the k-mask
    // widened as convert<TF512>(Mask<16>) widens it.
    FORCE_INLINE void unalignedStore(float* dest, const Mask<8, Meta>& mask) const {
        const __m256i lanes = _mm512_castsi512_si256(_mm512_maskz_set1_epi32(static_cast<__mmask16>(mask.data), -1));
        _mm256_maskstore_ps(impl::opaque(dest), lanes, _mm512_cvtpd_ps(data));
    }

    FORCE_INLINE double sum() const {
        // ((d0 + d1) + (d2 + d3)) + ((d4 + d5) + (d6 + d7)), the composites' tree.
        alignas(64) double v[8];
        _mm512_store_pd(v, data);
        return ((v[0] + v[1]) + (v[2] + v[3])) + ((v[4] + v[5]) + (v[6] + v[7]));
    }

    FORCE_INLINE TD512& operator+=(const TD512& rhs) {
        data = _mm512_add_pd(data, rhs.data);
        return *this;
    }

    FORCE_INLINE TD512& operator-=(const TD512& rhs) {
        data = _mm512_sub_pd(data, rhs.data);
        return *this;
    }

    FORCE_INLINE TD512& operator*=(const TD512& rhs) {
        data = _mm512_mul_pd(data, rhs.data);
        return *this;
    }

    FORCE_INLINE TD512& operator/=(const TD512& rhs) {
        data = _mm512_div_pd(data, rhs.data);
        return *this;
    }

    FORCE_INLINE TD512& operator&=(const TD512& rhs) {
    #if defined(TRIMD_HAS_MISCOMPILED_BROADCAST_BIT_OPERATIONS)
        data = _mm512_castsi512_pd(
            _mm512_maskz_and_epi32(static_cast<__mmask16>(0xFFFFu), _mm512_castpd_si512(data), _mm512_castpd_si512(rhs.data)));
    #else
        data = _mm512_castsi512_pd(_mm512_and_si512(_mm512_castpd_si512(data), _mm512_castpd_si512(rhs.data)));
    #endif
        return *this;
    }

    FORCE_INLINE TD512& operator|=(const TD512& rhs) {
    #if defined(TRIMD_HAS_MISCOMPILED_BROADCAST_BIT_OPERATIONS)
        data = _mm512_castsi512_pd(
            _mm512_maskz_or_epi32(static_cast<__mmask16>(0xFFFFu), _mm512_castpd_si512(data), _mm512_castpd_si512(rhs.data)));
    #else
        data = _mm512_castsi512_pd(_mm512_or_si512(_mm512_castpd_si512(data), _mm512_castpd_si512(rhs.data)));
    #endif
        return *this;
    }

    FORCE_INLINE TD512& operator^=(const TD512& rhs) {
    #if defined(TRIMD_HAS_MISCOMPILED_BROADCAST_BIT_OPERATIONS)
        data = _mm512_castsi512_pd(
            _mm512_maskz_xor_epi32(static_cast<__mmask16>(0xFFFFu), _mm512_castpd_si512(data), _mm512_castpd_si512(rhs.data)));
    #else
        data = _mm512_castsi512_pd(_mm512_xor_si512(_mm512_castpd_si512(data), _mm512_castpd_si512(rhs.data)));
    #endif
        return *this;
    }

    static constexpr FORCE_INLINE std::size_t size() {
        return 8u;
    }

    static constexpr FORCE_INLINE std::size_t alignment() {
        return alignof(__m512d);
    }

    static constexpr FORCE_INLINE FPModel model() {
        return Mode;
    }
};

template<FPModel Mode, typename Meta>
FORCE_INLINE TD512<Mode, Meta> operator==(const TD512<Mode, Meta>& lhs, const TD512<Mode, Meta>& rhs) {
    return convert<TD512<Mode, Meta>>(Mask<8, Meta>{_mm512_cmp_pd_mask(lhs.data, rhs.data, _CMP_EQ_OQ)});
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TD512<Mode, Meta> operator!=(const TD512<Mode, Meta>& lhs, const TD512<Mode, Meta>& rhs) {
    return convert<TD512<Mode, Meta>>(Mask<8, Meta>{_mm512_cmp_pd_mask(lhs.data, rhs.data, _CMP_NEQ_UQ)});
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TD512<Mode, Meta> operator<(const TD512<Mode, Meta>& lhs, const TD512<Mode, Meta>& rhs) {
    return convert<TD512<Mode, Meta>>(Mask<8, Meta>{_mm512_cmp_pd_mask(lhs.data, rhs.data, _CMP_LT_OQ)});
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TD512<Mode, Meta> operator<=(const TD512<Mode, Meta>& lhs, const TD512<Mode, Meta>& rhs) {
    return convert<TD512<Mode, Meta>>(Mask<8, Meta>{_mm512_cmp_pd_mask(lhs.data, rhs.data, _CMP_LE_OQ)});
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TD512<Mode, Meta> operator>(const TD512<Mode, Meta>& lhs, const TD512<Mode, Meta>& rhs) {
    return convert<TD512<Mode, Meta>>(Mask<8, Meta>{_mm512_cmp_pd_mask(lhs.data, rhs.data, _CMP_GT_OQ)});
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TD512<Mode, Meta> operator>=(const TD512<Mode, Meta>& lhs, const TD512<Mode, Meta>& rhs) {
    return convert<TD512<Mode, Meta>>(Mask<8, Meta>{_mm512_cmp_pd_mask(lhs.data, rhs.data, _CMP_GE_OQ)});
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TD512<Mode, Meta> operator+(const TD512<Mode, Meta>& lhs, const TD512<Mode, Meta>& rhs) {
    return TD512<Mode, Meta>(lhs) += rhs;
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TD512<Mode, Meta> operator-(const TD512<Mode, Meta>& lhs, const TD512<Mode, Meta>& rhs) {
    return TD512<Mode, Meta>(lhs) -= rhs;
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TD512<Mode, Meta> operator*(const TD512<Mode, Meta>& lhs, const TD512<Mode, Meta>& rhs) {
    return TD512<Mode, Meta>(lhs) *= rhs;
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TD512<Mode, Meta> operator/(const TD512<Mode, Meta>& lhs, const TD512<Mode, Meta>& rhs) {
    return TD512<Mode, Meta>(lhs) /= rhs;
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TD512<Mode, Meta> operator&(const TD512<Mode, Meta>& lhs, const TD512<Mode, Meta>& rhs) {
    return TD512<Mode, Meta>(lhs) &= rhs;
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TD512<Mode, Meta> operator|(const TD512<Mode, Meta>& lhs, const TD512<Mode, Meta>& rhs) {
    return TD512<Mode, Meta>(lhs) |= rhs;
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TD512<Mode, Meta> operator^(const TD512<Mode, Meta>& lhs, const TD512<Mode, Meta>& rhs) {
    return TD512<Mode, Meta>(lhs) ^= rhs;
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TD512<Mode, Meta> operator~(const TD512<Mode, Meta>& rhs) {
    return TD512<Mode, Meta>{_mm512_castsi512_pd(_mm512_xor_si512(_mm512_castpd_si512(rhs.data), _mm512_set1_epi32(-1)))};
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TD512<Mode, Meta> operator-(const TD512<Mode, Meta>& v) {
    #if defined(TRIMD_HAS_MISCOMPILED_BROADCAST_BIT_OPERATIONS)
    return TD512<Mode, Meta>{_mm512_castsi512_pd(_mm512_maskz_xor_epi32(static_cast<__mmask16>(0xFFFFu),
                                                                        _mm512_castpd_si512(v.data),
                                                                        _mm512_castpd_si512(_mm512_set1_pd(-0.0))))};
    #else
    return TD512<Mode, Meta>{
        _mm512_castsi512_pd(_mm512_xor_si512(_mm512_castpd_si512(v.data), _mm512_castpd_si512(_mm512_set1_pd(-0.0))))};
    #endif
}

    #ifdef TRIMD_ENABLE_FMA
template<FPModel Mode, typename Meta>
FORCE_INLINE TD512<Mode, Meta> fma(const TD512<Mode, Meta>& a, const TD512<Mode, Meta>& b, const TD512<Mode, Meta>& c) {
    return TD512<Mode, Meta>{_mm512_fmadd_pd(a.data, b.data, c.data)};
}
    #else
template<FPModel Mode, typename Meta>
FORCE_INLINE TD512<Mode, Meta> fma(const TD512<Mode, Meta>& a, const TD512<Mode, Meta>& b, const TD512<Mode, Meta>& c) {
    return TD512<Mode, Meta>{_mm512_add_pd(_mm512_mul_pd(a.data, b.data), c.data)};
}
    #endif  // TRIMD_ENABLE_FMA

// rcp and rsqrt: see trimd/Scalar.h. The AVX-512F estimates, below 2^-14 relative.
template<FPModel Mode, typename Meta>
FORCE_INLINE TD512<Mode, Meta> rcp(const TD512<Mode, Meta>& rhs) {
    return TD512<Mode, Meta>{_mm512_rcp14_pd(rhs.data)};
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TD512<Mode, Meta>(min)(const TD512<Mode, Meta>& lhs, const TD512<Mode, Meta>& rhs) {
    return TD512<Mode, Meta>{_mm512_min_pd(lhs.data, rhs.data)};
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TD512<Mode, Meta>(max)(const TD512<Mode, Meta>& lhs, const TD512<Mode, Meta>& rhs) {
    return TD512<Mode, Meta>{_mm512_max_pd(lhs.data, rhs.data)};
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TD512<Mode, Meta> abs(const TD512<Mode, Meta>& rhs) {
    return TD512<Mode, Meta>{
        _mm512_castsi512_pd(_mm512_andnot_si512(_mm512_castpd_si512(_mm512_set1_pd(-0.0)), _mm512_castpd_si512(rhs.data)))};
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TD512<Mode, Meta> andnot(const TD512<Mode, Meta>& lhs, const TD512<Mode, Meta>& rhs) {
    return TD512<Mode, Meta>{
        _mm512_castsi512_pd(_mm512_andnot_si512(_mm512_castpd_si512(lhs.data), _mm512_castpd_si512(rhs.data)))};
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TD512<Mode, Meta> rsqrt(const TD512<Mode, Meta>& rhs) {
    return TD512<Mode, Meta>{_mm512_rsqrt14_pd(rhs.data)};
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TD512<Mode, Meta> select(const TD512<Mode, Meta>& condition,
                                      const TD512<Mode, Meta>& a,
                                      const TD512<Mode, Meta>& b) {
    // The condition's sign bits as a k-mask (a signed compare against zero; movepi64_mask is AVX512DQ).
    const __mmask8 lanes = _mm512_cmplt_epi64_mask(_mm512_castpd_si512(condition.data), _mm512_setzero_si512());
    return TD512<Mode, Meta>{_mm512_mask_blend_pd(lanes, b.data, a.data)};
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TD512<Mode, Meta> copysign(const TD512<Mode, Meta>& magnitude, const TD512<Mode, Meta>& sign) {
    // Bitwise: select() on doubles picks whole lanes by the mask's sign bit, which would return sign unchanged.
    const TD512<Mode, Meta> signBit{-0.0};
    return (sign & signBit) | andnot(signBit, magnitude);
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TD512<Mode, Meta> sqrt(const TD512<Mode, Meta>& v) {
    return TD512<Mode, Meta>{_mm512_sqrt_pd(v.data)};
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TD512<Mode, Meta> sin(const TD512<Mode, Meta>& v) {
    return impl::apply(v, [](double x) { return std::sin(x); });
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TD512<Mode, Meta> cos(const TD512<Mode, Meta>& v) {
    return impl::apply(v, [](double x) { return std::cos(x); });
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TD512<Mode, Meta> asin(const TD512<Mode, Meta>& v) {
    return impl::apply(v, [](double x) { return std::asin(x); });
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TD512<Mode, Meta> acos(const TD512<Mode, Meta>& v) {
    return impl::apply(v, [](double x) { return std::acos(x); });
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TD512<Mode, Meta> atan2(const TD512<Mode, Meta>& y, const TD512<Mode, Meta>& x) {
    return impl::apply(y, x, [](double a, double b) { return std::atan2(a, b); });
}

using D512 = TD512<>;
using D512Fast = TD512<FPModel::Fast>;

// TI512, the integer lane vector: see trimd/Scalar.h. The comparisons produce a k-mask, widened to all-ones lanes.
template<FPModel Mode = FPModel::Precise, typename Meta = void>
struct TI512 {
    using value_type = std::int32_t;
    using meta = Meta;

    #if defined(TRIMD_HAS_UNALIGNED_REGISTERS)
    impl::UnalignedRegister<__m512i> data;
    #else
    __m512i data;
    #endif

    FORCE_INLINE TI512() :
        data{_mm512_setzero_si512()} {
    }

    FORCE_INLINE explicit TI512(__m512i value) :
        data{value} {
    }

    FORCE_INLINE explicit TI512(value_type value) :
        TI512{_mm512_set1_epi32(value)} {
    }

    FORCE_INLINE TI512(value_type v1,
                       value_type v2,
                       value_type v3,
                       value_type v4,
                       value_type v5,
                       value_type v6,
                       value_type v7,
                       value_type v8,
                       value_type v9,
                       value_type v10,
                       value_type v11,
                       value_type v12,
                       value_type v13,
                       value_type v14,
                       value_type v15,
                       value_type v16) :
        data{} {
        data = _mm512_set_epi32(v16, v15, v14, v13, v12, v11, v10, v9, v8, v7, v6, v5, v4, v3, v2, v1);
    }

    // Elements 0-7 from lo and 8-15 from hi, as fallback::T512{lo, hi} takes its halves: I512{lo, hi} in every TU.
    #if defined(TRIMD_HAS_AVX2)
    FORCE_INLINE TI512(const avx::TI256<Mode, Meta>& lo, const avx::TI256<Mode, Meta>& hi) :
        data{_mm512_inserti64x4(_mm512_castsi256_si512(lo.data), hi.data, 1)} {
    }
    #endif  // TRIMD_HAS_AVX2

    static FORCE_INLINE TI512 fromAlignedSource(const value_type* source) {
        return TI512{_mm512_load_si512(source)};
    }

    static FORCE_INLINE TI512 fromUnalignedSource(const value_type* source) {
        return TI512{_mm512_loadu_si512(source)};
    }

    static FORCE_INLINE TI512 loadSingleValue(const value_type* source) {
        return TI512{_mm512_maskz_loadu_epi32(__mmask16{1u}, source)};
    }

    template<typename T>
    static FORCE_INLINE void prefetchT0(const T* source) {
        TRIMD_IGNORE_OLD_STYLE_CAST_PUSH
        _mm_prefetch(reinterpret_cast<const char*>(source), _MM_HINT_T0);
        TRIMD_IGNORE_OLD_STYLE_CAST_POP
    }

    template<typename T>
    static FORCE_INLINE void prefetchT1(const T* source) {
        TRIMD_IGNORE_OLD_STYLE_CAST_PUSH
        _mm_prefetch(reinterpret_cast<const char*>(source), _MM_HINT_T1);
        TRIMD_IGNORE_OLD_STYLE_CAST_POP
    }

    template<typename T>
    static FORCE_INLINE void prefetchT2(const T* source) {
        TRIMD_IGNORE_OLD_STYLE_CAST_PUSH
        _mm_prefetch(reinterpret_cast<const char*>(source), _MM_HINT_T2);
        TRIMD_IGNORE_OLD_STYLE_CAST_POP
    }

    template<typename T>
    static FORCE_INLINE void prefetchNTA(const T* source) {
        TRIMD_IGNORE_OLD_STYLE_CAST_PUSH
        _mm_prefetch(reinterpret_cast<const char*>(source), _MM_HINT_NTA);
        TRIMD_IGNORE_OLD_STYLE_CAST_POP
    }

    FORCE_INLINE void alignedLoad(const value_type* source) {
        data = _mm512_load_si512(source);
    }

    FORCE_INLINE void unalignedLoad(const value_type* source) {
        data = _mm512_loadu_si512(source);
    }

    FORCE_INLINE void alignedStore(value_type* dest) const {
        _mm512_store_si512(dest, data);
    }

    FORCE_INLINE void unalignedStore(value_type* dest) const {
        _mm512_storeu_si512(dest, data);
    }

    FORCE_INLINE void alignedStore(value_type* dest, const Mask<16, Meta>& mask) const {
        _mm512_mask_store_epi32(impl::opaque(dest), static_cast<__mmask16>(mask.data), data);
    }

    FORCE_INLINE void unalignedStore(value_type* dest, const Mask<16, Meta>& mask) const {
        _mm512_mask_storeu_epi32(impl::opaque(dest), static_cast<__mmask16>(mask.data), data);
    }

    // The halves added, 512 to 256 to 128 bits, then the SSE tree (wrap-around, as +): the shape of the compilers'
    // _mm512_reduce_add_epi32, which GCC's adds over signed lanes, where a sum that wraps is an overflow.
    FORCE_INLINE value_type sum() const {
        const __m256i halves = _mm256_add_epi32(_mm512_castsi512_si256(data), _mm512_extracti64x4_epi64(data, 1));
        const __m128i quarters = _mm_add_epi32(_mm256_castsi256_si128(halves), _mm256_extracti128_si256(halves, 1));
        const __m128i pairs = _mm_add_epi32(quarters, _mm_shuffle_epi32(quarters, _MM_SHUFFLE(1, 0, 3, 2)));
        return _mm_cvtsi128_si32(_mm_add_epi32(pairs, _mm_shuffle_epi32(pairs, _MM_SHUFFLE(2, 3, 0, 1))));
    }

    FORCE_INLINE TI512& operator+=(const TI512& rhs) {
        data = _mm512_add_epi32(data, rhs.data);
        return *this;
    }

    FORCE_INLINE TI512& operator-=(const TI512& rhs) {
        data = _mm512_sub_epi32(data, rhs.data);
        return *this;
    }

    FORCE_INLINE TI512& operator&=(const TI512& rhs) {
    #if defined(TRIMD_HAS_MISCOMPILED_BROADCAST_BIT_OPERATIONS)
        data = _mm512_maskz_and_epi32(static_cast<__mmask16>(0xFFFFu), data, rhs.data);
    #else
        data = _mm512_and_si512(data, rhs.data);
    #endif
        return *this;
    }

    FORCE_INLINE TI512& operator|=(const TI512& rhs) {
    #if defined(TRIMD_HAS_MISCOMPILED_BROADCAST_BIT_OPERATIONS)
        data = _mm512_maskz_or_epi32(static_cast<__mmask16>(0xFFFFu), data, rhs.data);
    #else
        data = _mm512_or_si512(data, rhs.data);
    #endif
        return *this;
    }

    FORCE_INLINE TI512& operator^=(const TI512& rhs) {
    #if defined(TRIMD_HAS_MISCOMPILED_BROADCAST_BIT_OPERATIONS)
        data = _mm512_maskz_xor_epi32(static_cast<__mmask16>(0xFFFFu), data, rhs.data);
    #else
        data = _mm512_xor_si512(data, rhs.data);
    #endif
        return *this;
    }

    static constexpr FORCE_INLINE std::size_t size() {
        return 16u;
    }

    static constexpr FORCE_INLINE std::size_t alignment() {
        return alignof(__m512i);
    }

    static constexpr FORCE_INLINE FPModel model() {
        return Mode;
    }
};

template<FPModel Mode, typename Meta>
FORCE_INLINE TI512<Mode, Meta> operator==(const TI512<Mode, Meta>& lhs, const TI512<Mode, Meta>& rhs) {
    return convert<TI512<Mode, Meta>>(Mask<16, Meta>{_mm512_cmpeq_epi32_mask(lhs.data, rhs.data)});
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TI512<Mode, Meta> operator!=(const TI512<Mode, Meta>& lhs, const TI512<Mode, Meta>& rhs) {
    return convert<TI512<Mode, Meta>>(Mask<16, Meta>{_mm512_cmpneq_epi32_mask(lhs.data, rhs.data)});
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TI512<Mode, Meta> operator<(const TI512<Mode, Meta>& lhs, const TI512<Mode, Meta>& rhs) {
    return convert<TI512<Mode, Meta>>(Mask<16, Meta>{_mm512_cmplt_epi32_mask(lhs.data, rhs.data)});
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TI512<Mode, Meta> operator<=(const TI512<Mode, Meta>& lhs, const TI512<Mode, Meta>& rhs) {
    return convert<TI512<Mode, Meta>>(Mask<16, Meta>{_mm512_cmple_epi32_mask(lhs.data, rhs.data)});
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TI512<Mode, Meta> operator>(const TI512<Mode, Meta>& lhs, const TI512<Mode, Meta>& rhs) {
    return convert<TI512<Mode, Meta>>(Mask<16, Meta>{_mm512_cmpgt_epi32_mask(lhs.data, rhs.data)});
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TI512<Mode, Meta> operator>=(const TI512<Mode, Meta>& lhs, const TI512<Mode, Meta>& rhs) {
    return convert<TI512<Mode, Meta>>(Mask<16, Meta>{_mm512_cmpge_epi32_mask(lhs.data, rhs.data)});
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TI512<Mode, Meta> operator+(const TI512<Mode, Meta>& lhs, const TI512<Mode, Meta>& rhs) {
    return TI512<Mode, Meta>(lhs) += rhs;
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TI512<Mode, Meta> operator-(const TI512<Mode, Meta>& lhs, const TI512<Mode, Meta>& rhs) {
    return TI512<Mode, Meta>(lhs) -= rhs;
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TI512<Mode, Meta> operator&(const TI512<Mode, Meta>& lhs, const TI512<Mode, Meta>& rhs) {
    return TI512<Mode, Meta>(lhs) &= rhs;
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TI512<Mode, Meta> operator|(const TI512<Mode, Meta>& lhs, const TI512<Mode, Meta>& rhs) {
    return TI512<Mode, Meta>(lhs) |= rhs;
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TI512<Mode, Meta> operator^(const TI512<Mode, Meta>& lhs, const TI512<Mode, Meta>& rhs) {
    return TI512<Mode, Meta>(lhs) ^= rhs;
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TI512<Mode, Meta> operator~(const TI512<Mode, Meta>& rhs) {
    return TI512<Mode, Meta>{_mm512_xor_si512(rhs.data, _mm512_set1_epi32(-1))};
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TI512<Mode, Meta> operator-(const TI512<Mode, Meta>& rhs) {
    return TI512<Mode, Meta>{_mm512_sub_epi32(_mm512_setzero_si512(), rhs.data)};
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TI512<Mode, Meta> andnot(const TI512<Mode, Meta>& lhs, const TI512<Mode, Meta>& rhs) {
    return TI512<Mode, Meta>{_mm512_andnot_si512(lhs.data, rhs.data)};
}

// The comparisons' masks applied: the sign bits as a k-mask (a signed compare below zero), then the blend, b where the
// bit is clear and a where it is set.
template<FPModel Mode, typename Meta>
FORCE_INLINE TI512<Mode, Meta> select(const TI512<Mode, Meta>& condition,
                                      const TI512<Mode, Meta>& a,
                                      const TI512<Mode, Meta>& b) {
    return TI512<Mode, Meta>{
        _mm512_mask_blend_epi32(_mm512_cmplt_epi32_mask(condition.data, _mm512_setzero_si512()), b.data, a.data)};
}

// abs(INT32_MIN) is INT32_MIN (two's complement).
template<FPModel Mode, typename Meta>
FORCE_INLINE TI512<Mode, Meta> abs(const TI512<Mode, Meta>& rhs) {
    return TI512<Mode, Meta>{_mm512_abs_epi32(rhs.data)};
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TI512<Mode, Meta>(min)(const TI512<Mode, Meta>& lhs, const TI512<Mode, Meta>& rhs) {
    return TI512<Mode, Meta>{_mm512_min_epi32(lhs.data, rhs.data)};
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TI512<Mode, Meta>(max)(const TI512<Mode, Meta>& lhs, const TI512<Mode, Meta>& rhs) {
    return TI512<Mode, Meta>{_mm512_max_epi32(lhs.data, rhs.data)};
}

template<typename TTarget, FPModel Mode, typename Meta>
FORCE_INLINE typename std::enable_if<std::is_same<TTarget, TI512<Mode, Meta>>::value, TTarget>::type
bitcast(const TF512<Mode, Meta>& source) {
    return TTarget{_mm512_castps_si512(source.data)};
}

template<typename TTarget, FPModel Mode, typename Meta>
FORCE_INLINE typename std::enable_if<std::is_same<TTarget, TF512<Mode, Meta>>::value, TTarget>::type
bitcast(const TI512<Mode, Meta>& source) {
    return TTarget{_mm512_castsi512_ps(source.data)};
}

using I512 = TI512<>;
using I512Fast = TI512<FPModel::Fast>;

}  // namespace avx512

namespace impl {

template<FPModel Mode, typename Meta>
struct LaneOf<avx512::TF512<Mode, Meta>> {
    using type = sse::TF128<Mode, 1, Meta>;
};

// A k-mask's bits in a general register. GCC with its PR 117159 (12.3 to 13.3 measured, at -O3) keeps the widened value
// in a k register once AVX512BW lets one hold 32 bits and spills it with the k-mask's own narrow store (kmovw), so the
// upper bytes of a Mask's data keep the stack slot's earlier contents; the empty asm takes the value in a general
// register, which a kmov zero-extends into.
FORCE_INLINE std::uint32_t bitmask(std::uint32_t bits) {
    #if defined(__GNUC__) && !defined(__clang__) && defined(__AVX512BW__)
    __asm__("" : "+r"(bits));
    #endif
    return bits;
}

// The k-mask's two directions: a signed compare against zero reads the sign bits (movepi32_mask / movepi64_mask are
// AVX512DQ), a masked move of all ones widens it (the 64-bit form moves 32-bit all ones: no scalar 64-bit operand, which
// 32-bit x86 builds lack).
template<FPModel Mode, typename Meta>
struct Convert<Mask<16, Meta>, avx512::TF512<Mode, Meta>> {
    static FORCE_INLINE Mask<16, Meta> convert(const avx512::TF512<Mode, Meta>& source) {
        return Mask<16, Meta>{bitmask(_mm512_cmplt_epi32_mask(_mm512_castps_si512(source.data), _mm512_setzero_si512()))};
    }
};

// The masked move of all ones is the AVX-512F form (movm_epi32 is AVX-512DQ); the comparisons widen their k-mask through it.
template<FPModel Mode, typename Meta>
struct Convert<avx512::TF512<Mode, Meta>, Mask<16, Meta>> {
    static FORCE_INLINE avx512::TF512<Mode, Meta> convert(const Mask<16, Meta>& source) {
        return avx512::TF512<Mode, Meta>{_mm512_castsi512_ps(_mm512_maskz_set1_epi32(static_cast<__mmask16>(source.data), -1))};
    }
};

template<FPModel Mode, typename Meta>
struct Convert<Mask<8, Meta>, avx512::TD512<Mode, Meta>> {
    static FORCE_INLINE Mask<8, Meta> convert(const avx512::TD512<Mode, Meta>& source) {
        return Mask<8, Meta>{bitmask(_mm512_cmplt_epi64_mask(_mm512_castpd_si512(source.data), _mm512_setzero_si512()))};
    }
};

template<FPModel Mode, typename Meta>
struct Convert<avx512::TD512<Mode, Meta>, Mask<8, Meta>> {
    static FORCE_INLINE avx512::TD512<Mode, Meta> convert(const Mask<8, Meta>& source) {
        return avx512::TD512<Mode, Meta>{
            _mm512_castsi512_pd(_mm512_maskz_mov_epi64(static_cast<__mmask8>(source.data), _mm512_set1_epi32(-1)))};
    }
};

template<FPModel Mode, typename Meta>
struct Convert<Mask<16, Meta>, avx512::TI512<Mode, Meta>> {
    static FORCE_INLINE Mask<16, Meta> convert(const avx512::TI512<Mode, Meta>& source) {
        return Mask<16, Meta>{bitmask(_mm512_cmplt_epi32_mask(source.data, _mm512_setzero_si512()))};
    }
};

template<FPModel Mode, typename Meta>
struct Convert<avx512::TI512<Mode, Meta>, Mask<16, Meta>> {
    static FORCE_INLINE avx512::TI512<Mode, Meta> convert(const Mask<16, Meta>& source) {
        return avx512::TI512<Mode, Meta>{_mm512_maskz_set1_epi32(static_cast<__mmask16>(source.data), -1)};
    }
};

template<FPModel Mode, typename Meta>
struct Convert<avx512::TI512<Mode, Meta>, avx512::TF512<Mode, Meta>> {
    static FORCE_INLINE avx512::TI512<Mode, Meta> convert(const avx512::TF512<Mode, Meta>& source) {
        return avx512::TI512<Mode, Meta>{_mm512_cvttps_epi32(source.data)};
    }
};

template<FPModel Mode, typename Meta>
struct Convert<avx512::TF512<Mode, Meta>, avx512::TI512<Mode, Meta>> {
    static FORCE_INLINE avx512::TF512<Mode, Meta> convert(const avx512::TI512<Mode, Meta>& source) {
        return avx512::TF512<Mode, Meta>{_mm512_cvtepi32_ps(source.data)};
    }
};

}  // namespace impl

}  // namespace trimd

TRIMD_IGNORE_TRUNCATED_CONSTANT_POP

#endif  // TRIMD_ENABLE_AVX512
