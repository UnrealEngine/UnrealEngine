// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#ifdef TRIMD_ENABLE_AVX
    #if !defined(TRIMD_ENABLE_SSE)
        #error "AVX sits on SSE: TRIMD_ENABLE_AVX requires TRIMD_ENABLE_SSE."
    #endif
    #include "trimd/FPModel.h"
    #include "trimd/Fallback.h"
    #include "trimd/Macros.h"
    #include "trimd/Platform.h"
    #include "trimd/SSE.h"
    #include "trimd/Shim.h"
    #include "trimd/Utils.h"

    #include <immintrin.h>

namespace trimd {

namespace avx {

// TF256 is parameterized on a compile-time FPModel tag. The two instantiations
// (`Precise` and `Fast`) share the source body - the tag serves purely as a
// symbol-mangling discriminator so the same kernel template instantiated on
// `TF256<FPModel::Precise>` and `TF256<FPModel::Fast>` produces distinct,
// coexisting symbols in the binary. That lets a single binary host both an
// AVX-only kernel and an AVX2+FMA kernel; the runtime dispatcher picks based
// on detected CPU features.
//
// Codegen difference between the two arms comes from the TU: the `Fast`
// instantiation lives in a TU whose AVX region declares the FMA feature and
// whose TRIMD_FAST_FP region (or `-mfma -ffp-contract=fast` / `/arch:AVX2
// /fp:fast` command line) lets the compiler fuse `a*b + c` into `vfmadd`; the
// `Precise` instantiation never contracts, so it runs on CPUs without FMA
// unless a kernel calls fma(), which requests the fused instruction on
// either model where the TU has FMA.
//
// `using F256 = TF256<FPModel::Precise>;` provides the backwards-compatible alias so
// existing uses of `trimd::avx::F256` continue to work unchanged.
// `using F256Fast = TF256<FPModel::Fast>;` is the explicit Fast-arm alias used
// by the Fast kernel TUs.
template<FPModel Mode = FPModel::Precise, typename Meta = void>
struct TF256 {
    using value_type = float;
    using meta = Meta;

    #if defined(TRIMD_HAS_UNALIGNED_REGISTERS)
    impl::UnalignedRegister<__m256> data;
    #else
    __m256 data;
    #endif

    FORCE_INLINE TF256() :
        data{_mm256_setzero_ps()} {
    }

    FORCE_INLINE explicit TF256(__m256 value) :
        data{value} {
    }

    FORCE_INLINE explicit TF256(float value) :
        TF256{_mm256_set1_ps(value)} {
    }

    FORCE_INLINE TF256(float v1, float v2, float v3, float v4, float v5, float v6, float v7, float v8) :
        data{_mm256_set_ps(v8, v7, v6, v5, v4, v3, v2, v1)} {
    }

    // Elements 0-3 from lo and 4-7 from hi, as fallback::T256{lo, hi} takes its halves: F256{lo, hi} in every TU.
    FORCE_INLINE TF256(const sse::TF128<Mode, 4, Meta>& lo, const sse::TF128<Mode, 4, Meta>& hi) :
        data{_mm256_insertf128_ps(_mm256_castps128_ps256(lo.data), hi.data, 1)} {
    }

    static FORCE_INLINE TF256 fromAlignedSource(const float* source) {
        return TF256{_mm256_load_ps(source)};
    }

    static FORCE_INLINE TF256 fromUnalignedSource(const float* source) {
        return TF256{_mm256_loadu_ps(source)};
    }

    static FORCE_INLINE TF256 loadSingleValue(const float* source) {
        const __m256i mask = _mm256_set_epi32(0, 0, 0, 0, 0, 0, 0, -1);
        return TF256{_mm256_maskload_ps(source, mask)};
    }

    #ifdef TRIMD_ENABLE_F16C
    // The 16-bit members are defined out of class, where F16C is a per-function target (TRIMD_TARGET_F16C TRIMD_TARGET_INLINE).
    static TF256 fromAlignedSource(const std::uint16_t* source);
    static TF256 fromUnalignedSource(const std::uint16_t* source);
    static TF256 loadSingleValue(const std::uint16_t* source);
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
        data = _mm256_load_ps(source);
    }

    FORCE_INLINE void unalignedLoad(const float* source) {
        data = _mm256_loadu_ps(source);
    }

    FORCE_INLINE void alignedStore(float* dest) const {
        _mm256_store_ps(dest, data);
    }

    FORCE_INLINE void unalignedStore(float* dest) const {
        _mm256_storeu_ps(dest, data);
    }

    // vmaskmovps reads each mask element's sign bit and leaves the other elements' memory untouched; it has no aligned
    // form and faults on no alignment, so the two forms are one instruction. The Mask widens to the lane mask first
    // (convert<TF256>), which a loop over one mask hoists.
    FORCE_INLINE void alignedStore(float* dest, const Mask<8, Meta>& mask) const {
    #ifdef TRIMD_ENABLE_AVX_MASKED_STORE_INSTRUCTION
        _mm256_maskstore_ps(impl::opaque(dest), _mm256_castps_si256(convert<TF256>(mask).data), data);
    #else
        sse::TF128<Mode, 4, Meta>{_mm256_castps256_ps128(data)}.alignedStore(dest, Mask<4, Meta>{mask.data});
        sse::TF128<Mode, 4, Meta>{_mm256_extractf128_ps(data, 1)}.alignedStore(dest + 4, Mask<4, Meta>{mask.data >> 4u});
    #endif  // TRIMD_ENABLE_AVX_MASKED_STORE_INSTRUCTION
    }

    FORCE_INLINE void unalignedStore(float* dest, const Mask<8, Meta>& mask) const {
        alignedStore(dest, mask);
    }

    #ifdef TRIMD_ENABLE_F16C
    void alignedLoad(const std::uint16_t* source);
    void unalignedLoad(const std::uint16_t* source);
    void alignedStore(std::uint16_t* dest) const;
    void unalignedStore(std::uint16_t* dest) const;
    void alignedStore(std::uint16_t* dest, const Mask<8, Meta>& mask) const;
    void unalignedStore(std::uint16_t* dest, const Mask<8, Meta>& mask) const;
    #endif  // TRIMD_ENABLE_F16C

    FORCE_INLINE float sum() const {
        // (data[3] + data[7], data[2] + data[6], data[1] + data[5], data[0] + data[4])
        const __m128 x128 = _mm_add_ps(_mm256_extractf128_ps(data, 1), _mm256_castps256_ps128(data));
        // (-, -, data[1] + data[3] + data[5] + data[7], data[0] + data[2] + data[4] + data[6])
        const __m128 x64 = _mm_add_ps(x128, _mm_movehl_ps(x128, x128));
        // (-, -, -, data[0] + data[1] + data[2] + data[3] + data[4] + data[5] + data[6] + data[7])
        const __m128 x32 = _mm_add_ss(x64, _mm_shuffle_ps(x64, x64, 0x55));
        return _mm_cvtss_f32(x32);
    }

    FORCE_INLINE TF256& operator+=(const TF256& rhs) {
        data = _mm256_add_ps(data, rhs.data);
        return *this;
    }

    FORCE_INLINE TF256& operator-=(const TF256& rhs) {
        data = _mm256_sub_ps(data, rhs.data);
        return *this;
    }

    FORCE_INLINE TF256& operator*=(const TF256& rhs) {
        data = _mm256_mul_ps(data, rhs.data);
        return *this;
    }

    // Under TRIMD_ENABLE_FAST_DIVISION the reciprocal estimate refined by one Newton-Raphson step
    // (about 23 significant bits from vrcpps's 12) multiplies instead of the IEEE quotient.
    FORCE_INLINE TF256& operator/=(const TF256& rhs) {
    #ifdef TRIMD_ENABLE_FAST_DIVISION
        const __m256 reciprocal0 = _mm256_rcp_ps(rhs.data);
        const __m256 reciprocal1 =
            _mm256_mul_ps(reciprocal0, _mm256_sub_ps(_mm256_set1_ps(2.0f), _mm256_mul_ps(rhs.data, reciprocal0)));
        data = _mm256_mul_ps(data, reciprocal1);
    #else
        data = _mm256_div_ps(data, rhs.data);
    #endif  // TRIMD_ENABLE_FAST_DIVISION
        return *this;
    }

    FORCE_INLINE TF256& operator&=(const TF256& rhs) {
        data = _mm256_and_ps(data, rhs.data);
        return *this;
    }

    FORCE_INLINE TF256& operator|=(const TF256& rhs) {
        data = _mm256_or_ps(data, rhs.data);
        return *this;
    }

    FORCE_INLINE TF256& operator^=(const TF256& rhs) {
        data = _mm256_xor_ps(data, rhs.data);
        return *this;
    }

    static constexpr FORCE_INLINE std::size_t size() {
        return sizeof(__m256) / sizeof(float);
    }

    static constexpr FORCE_INLINE std::size_t alignment() {
        return alignof(__m256);
    }

    static constexpr FORCE_INLINE FPModel model() {
        return Mode;
    }
};

// The Precise arm.
using F256 = TF256<FPModel::Precise>;

// Explicit Fast-arm alias. Used by the per-arm Fast kernel TUs and the
// dispatcher in Utils.h to produce distinct template instantiations from the
// Precise arm. Same body / methods; distinct mangled symbols.
using F256Fast = TF256<FPModel::Fast>;

    #ifdef TRIMD_ENABLE_F16C

template<FPModel Mode, typename Meta>
TRIMD_TARGET_F16C TRIMD_TARGET_INLINE TF256<Mode, Meta> TF256<Mode, Meta>::fromAlignedSource(const std::uint16_t* source) {
    return TF256<Mode, Meta>{_mm256_cvtph_ps(_mm_load_si128(reinterpret_cast<const __m128i*>(source)))};
}

template<FPModel Mode, typename Meta>
TRIMD_TARGET_F16C TRIMD_TARGET_INLINE TF256<Mode, Meta> TF256<Mode, Meta>::fromUnalignedSource(const std::uint16_t* source) {
    return TF256<Mode, Meta>{_mm256_cvtph_ps(_mm_loadu_si128(reinterpret_cast<const __m128i*>(source)))};
}

template<FPModel Mode, typename Meta>
TRIMD_TARGET_F16C TRIMD_TARGET_INLINE TF256<Mode, Meta> TF256<Mode, Meta>::loadSingleValue(const std::uint16_t* source) {
    return TF256<Mode, Meta>{_mm256_cvtph_ps(_mm_loadu_si16(source))};
}

template<FPModel Mode, typename Meta>
TRIMD_TARGET_F16C TRIMD_TARGET_INLINE void TF256<Mode, Meta>::alignedLoad(const std::uint16_t* source) {
    data = _mm256_cvtph_ps(_mm_load_si128(reinterpret_cast<const __m128i*>(source)));
}

template<FPModel Mode, typename Meta>
TRIMD_TARGET_F16C TRIMD_TARGET_INLINE void TF256<Mode, Meta>::unalignedLoad(const std::uint16_t* source) {
    data = _mm256_cvtph_ps(_mm_loadu_si128(reinterpret_cast<const __m128i*>(source)));
}

template<FPModel Mode, typename Meta>
TRIMD_TARGET_F16C TRIMD_TARGET_INLINE void TF256<Mode, Meta>::alignedStore(std::uint16_t* dest) const {
    TRIMD_IGNORE_OLD_STYLE_CAST_PUSH
    TRIMD_IGNORE_USELESS_CAST_PUSH
    _mm_store_si128(reinterpret_cast<__m128i*>(dest), _mm256_cvtps_ph(data, _MM_FROUND_CUR_DIRECTION));
    TRIMD_IGNORE_USELESS_CAST_POP
    TRIMD_IGNORE_OLD_STYLE_CAST_POP
}

template<FPModel Mode, typename Meta>
TRIMD_TARGET_F16C TRIMD_TARGET_INLINE void TF256<Mode, Meta>::unalignedStore(std::uint16_t* dest) const {
    TRIMD_IGNORE_OLD_STYLE_CAST_PUSH
    TRIMD_IGNORE_USELESS_CAST_PUSH
    _mm_storeu_si128(reinterpret_cast<__m128i*>(dest), _mm256_cvtps_ph(data, _MM_FROUND_CUR_DIRECTION));
    TRIMD_IGNORE_USELESS_CAST_POP
    TRIMD_IGNORE_OLD_STYLE_CAST_POP
}

// Each 128-bit half converts and stores its own four halves (no masked 16-bit store below AVX-512BW).
template<FPModel Mode, typename Meta>
TRIMD_TARGET_F16C TRIMD_TARGET_INLINE void TF256<Mode, Meta>::alignedStore(std::uint16_t* dest, const Mask<8, Meta>& mask) const {
    sse::TF128<Mode, 4, Meta>{_mm256_castps256_ps128(data)}.alignedStore(dest, Mask<4, Meta>{mask.data});
    sse::TF128<Mode, 4, Meta>{_mm256_extractf128_ps(data, 1)}.alignedStore(dest + 4, Mask<4, Meta>{mask.data >> 4u});
}

template<FPModel Mode, typename Meta>
TRIMD_TARGET_F16C TRIMD_TARGET_INLINE void TF256<Mode, Meta>::unalignedStore(std::uint16_t* dest,
                                                                             const Mask<8, Meta>& mask) const {
    alignedStore(dest, mask);
}

    #endif  // TRIMD_ENABLE_F16C

template<FPModel Mode, typename Meta>
FORCE_INLINE TF256<Mode, Meta> operator==(const TF256<Mode, Meta>& lhs, const TF256<Mode, Meta>& rhs) {
    return TF256<Mode, Meta>{_mm256_cmp_ps(lhs.data, rhs.data, _CMP_EQ_OQ)};
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TF256<Mode, Meta> operator!=(const TF256<Mode, Meta>& lhs, const TF256<Mode, Meta>& rhs) {
    return TF256<Mode, Meta>{_mm256_cmp_ps(lhs.data, rhs.data, _CMP_NEQ_UQ)};
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TF256<Mode, Meta> operator<(const TF256<Mode, Meta>& lhs, const TF256<Mode, Meta>& rhs) {
    return TF256<Mode, Meta>{_mm256_cmp_ps(lhs.data, rhs.data, _CMP_LT_OQ)};
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TF256<Mode, Meta> operator<=(const TF256<Mode, Meta>& lhs, const TF256<Mode, Meta>& rhs) {
    return TF256<Mode, Meta>{_mm256_cmp_ps(lhs.data, rhs.data, _CMP_LE_OQ)};
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TF256<Mode, Meta> operator>(const TF256<Mode, Meta>& lhs, const TF256<Mode, Meta>& rhs) {
    return TF256<Mode, Meta>{_mm256_cmp_ps(lhs.data, rhs.data, _CMP_GT_OQ)};
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TF256<Mode, Meta> operator>=(const TF256<Mode, Meta>& lhs, const TF256<Mode, Meta>& rhs) {
    return TF256<Mode, Meta>{_mm256_cmp_ps(lhs.data, rhs.data, _CMP_GE_OQ)};
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TF256<Mode, Meta> operator+(const TF256<Mode, Meta>& lhs, const TF256<Mode, Meta>& rhs) {
    return TF256<Mode, Meta>(lhs) += rhs;
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TF256<Mode, Meta> operator-(const TF256<Mode, Meta>& lhs, const TF256<Mode, Meta>& rhs) {
    return TF256<Mode, Meta>(lhs) -= rhs;
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TF256<Mode, Meta> operator*(const TF256<Mode, Meta>& lhs, const TF256<Mode, Meta>& rhs) {
    return TF256<Mode, Meta>(lhs) *= rhs;
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TF256<Mode, Meta> operator/(const TF256<Mode, Meta>& lhs, const TF256<Mode, Meta>& rhs) {
    return TF256<Mode, Meta>(lhs) /= rhs;
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TF256<Mode, Meta> operator&(const TF256<Mode, Meta>& lhs, const TF256<Mode, Meta>& rhs) {
    return TF256<Mode, Meta>(lhs) &= rhs;
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TF256<Mode, Meta> operator|(const TF256<Mode, Meta>& lhs, const TF256<Mode, Meta>& rhs) {
    return TF256<Mode, Meta>(lhs) |= rhs;
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TF256<Mode, Meta> operator^(const TF256<Mode, Meta>& lhs, const TF256<Mode, Meta>& rhs) {
    return TF256<Mode, Meta>(lhs) ^= rhs;
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TF256<Mode, Meta> operator~(const TF256<Mode, Meta>& rhs) {
    TF256<Mode, Meta> result{_mm256_castsi256_ps(_mm256_set1_epi32(-1))};
    return (result ^= rhs);
}

template<FPModel Mode, typename Meta>
FORCE_INLINE void transpose(TF256<Mode, Meta>& row0,
                            TF256<Mode, Meta>& row1,
                            TF256<Mode, Meta>& row2,
                            TF256<Mode, Meta>& row3,
                            TF256<Mode, Meta>& row4,
                            TF256<Mode, Meta>& row5,
                            TF256<Mode, Meta>& row6,
                            TF256<Mode, Meta>& row7) {
    __m256 t0 = _mm256_unpacklo_ps(row0.data, row1.data);
    __m256 t1 = _mm256_unpackhi_ps(row0.data, row1.data);
    __m256 t2 = _mm256_unpacklo_ps(row2.data, row3.data);
    __m256 t3 = _mm256_unpackhi_ps(row2.data, row3.data);
    __m256 t4 = _mm256_unpacklo_ps(row4.data, row5.data);
    __m256 t5 = _mm256_unpackhi_ps(row4.data, row5.data);
    __m256 t6 = _mm256_unpacklo_ps(row6.data, row7.data);
    __m256 t7 = _mm256_unpackhi_ps(row6.data, row7.data);
    __m256 tt0 = _mm256_shuffle_ps(t0, t2, _MM_SHUFFLE(1, 0, 1, 0));
    __m256 tt1 = _mm256_shuffle_ps(t0, t2, _MM_SHUFFLE(3, 2, 3, 2));
    __m256 tt2 = _mm256_shuffle_ps(t1, t3, _MM_SHUFFLE(1, 0, 1, 0));
    __m256 tt3 = _mm256_shuffle_ps(t1, t3, _MM_SHUFFLE(3, 2, 3, 2));
    __m256 tt4 = _mm256_shuffle_ps(t4, t6, _MM_SHUFFLE(1, 0, 1, 0));
    __m256 tt5 = _mm256_shuffle_ps(t4, t6, _MM_SHUFFLE(3, 2, 3, 2));
    __m256 tt6 = _mm256_shuffle_ps(t5, t7, _MM_SHUFFLE(1, 0, 1, 0));
    __m256 tt7 = _mm256_shuffle_ps(t5, t7, _MM_SHUFFLE(3, 2, 3, 2));
    row0.data = _mm256_permute2f128_ps(tt0, tt4, 0x20);
    row1.data = _mm256_permute2f128_ps(tt1, tt5, 0x20);
    row2.data = _mm256_permute2f128_ps(tt2, tt6, 0x20);
    row3.data = _mm256_permute2f128_ps(tt3, tt7, 0x20);
    row4.data = _mm256_permute2f128_ps(tt0, tt4, 0x31);
    row5.data = _mm256_permute2f128_ps(tt1, tt5, 0x31);
    row6.data = _mm256_permute2f128_ps(tt2, tt6, 0x31);
    row7.data = _mm256_permute2f128_ps(tt3, tt7, 0x31);
}

    // Fused multiply-add: returns a*b + c. Uses _mm256_fmadd_ps when the TU has
    // opted into FMA codegen via TRIMD_ENABLE_FMA; otherwise falls back to
    // `(a*b) + c`, rounded twice. Where the TU has FMA, a call to fma() requests
    // the fused instruction on either FPModel; what the model decides is whether
    // a written `a*b + c` may be contracted (Fast) or not (Precise).
    #ifdef TRIMD_ENABLE_FMA
template<FPModel Mode, typename Meta>
TRIMD_TARGET_FMA TRIMD_TARGET_INLINE TF256<Mode, Meta> fma(const TF256<Mode, Meta>& a,
                                                           const TF256<Mode, Meta>& b,
                                                           const TF256<Mode, Meta>& c) {
    return TF256<Mode, Meta>{_mm256_fmadd_ps(a.data, b.data, c.data)};
}
    #else
template<FPModel Mode, typename Meta>
FORCE_INLINE TF256<Mode, Meta> fma(const TF256<Mode, Meta>& a, const TF256<Mode, Meta>& b, const TF256<Mode, Meta>& c) {
    return TF256<Mode, Meta>{_mm256_add_ps(_mm256_mul_ps(a.data, b.data), c.data)};
}
    #endif  // TRIMD_ENABLE_FMA

// rcp, min, max: see trimd/Scalar.h.
template<FPModel Mode, typename Meta>
FORCE_INLINE TF256<Mode, Meta> rcp(const TF256<Mode, Meta>& rhs) {
    return TF256<Mode, Meta>{_mm256_rcp_ps(rhs.data)};
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TF256<Mode, Meta>(min)(const TF256<Mode, Meta>& lhs, const TF256<Mode, Meta>& rhs) {
    return TF256<Mode, Meta>{_mm256_min_ps(lhs.data, rhs.data)};
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TF256<Mode, Meta>(max)(const TF256<Mode, Meta>& lhs, const TF256<Mode, Meta>& rhs) {
    return TF256<Mode, Meta>{_mm256_max_ps(lhs.data, rhs.data)};
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TF256<Mode, Meta> abs(const TF256<Mode, Meta>& rhs) {
    const __m256 ABSMASK = _mm256_castsi256_ps(_mm256_set1_epi32(~(1 << 31)));
    return TF256<Mode, Meta>{_mm256_and_ps(ABSMASK, rhs.data)};
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TF256<Mode, Meta> andnot(const TF256<Mode, Meta>& lhs, const TF256<Mode, Meta>& rhs) {
    return TF256<Mode, Meta>{_mm256_andnot_ps(lhs.data, rhs.data)};
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TF256<Mode, Meta> rsqrt(const TF256<Mode, Meta>& rhs) {
    #ifndef TRIMD_ENABLE_FAST_INVERSE_SQRT
    return TF256<Mode, Meta>{_mm256_rsqrt_ps(rhs.data)};
    #else
        // The initial guess shifts and subtracts the bit pattern; 256-bit integer instructions are AVX2, so the AVX
        // form goes through the two 128-bit halves.
        #if defined(TRIMD_HAS_AVX2)
    const __m256i shifted = _mm256_srli_epi32(_mm256_castps_si256(rhs.data), 1);
    const __m256i subtracted = _mm256_sub_epi32(_mm256_set1_epi32(0x5f1ffff9), shifted);
    TF256<Mode, Meta> result{_mm256_castsi256_ps(subtracted)};
        #else
    const __m128 lower = _mm256_castps256_ps128(rhs.data);
    const __m128 upper = _mm256_extractf128_ps(rhs.data, 1);
    const __m128i shiftedLower = _mm_srli_epi32(_mm_castps_si128(lower), 1);
    const __m128i shiftedUpper = _mm_srli_epi32(_mm_castps_si128(upper), 1);
    const __m128i subtractedLower = _mm_sub_epi32(_mm_set1_epi32(0x5f1ffff9), shiftedLower);
    const __m128i subtractedUpper = _mm_sub_epi32(_mm_set1_epi32(0x5f1ffff9), shiftedUpper);
    TF256<Mode, Meta> result{
        _mm256_insertf128_ps(_mm256_castps128_ps256(_mm_castsi128_ps(subtractedLower)), _mm_castsi128_ps(subtractedUpper), 1)};
        #endif
    result *= TF256<Mode, Meta>{0.703952253f} * (TF256<Mode, Meta>{2.38924456f} - rhs * result * result);
    return result;
    #endif  // TRIMD_ENABLE_FAST_INVERSE_SQRT
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TF256<Mode, Meta> select(const TF256<Mode, Meta>& condition,
                                      const TF256<Mode, Meta>& a,
                                      const TF256<Mode, Meta>& b) {
    return (condition & a) | andnot(condition, b);
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TF256<Mode, Meta> copysign(const TF256<Mode, Meta>& magnitude, const TF256<Mode, Meta>& sign) {
    return select(TF256<Mode, Meta>{-0.0f}, sign, magnitude);
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TF256<Mode, Meta> sqrt(const TF256<Mode, Meta>& v) {
    return TF256<Mode, Meta>{_mm256_sqrt_ps(v.data)};
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TF256<Mode, Meta> operator-(const TF256<Mode, Meta>& v) {
    return v ^ TF256<Mode, Meta>{-0.0f};
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TF256<Mode, Meta> sin(const TF256<Mode, Meta>& v) {
    return impl::apply(v, [](float x) { return std::sin(x); });
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TF256<Mode, Meta> cos(const TF256<Mode, Meta>& v) {
    return impl::apply(v, [](float x) { return std::cos(x); });
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TF256<Mode, Meta> asin(const TF256<Mode, Meta>& v) {
    return impl::apply(v, [](float x) { return std::asin(x); });
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TF256<Mode, Meta> acos(const TF256<Mode, Meta>& v) {
    return impl::apply(v, [](float x) { return std::acos(x); });
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TF256<Mode, Meta> atan2(const TF256<Mode, Meta>& y, const TF256<Mode, Meta>& x) {
    return impl::apply(y, x, [](float a, float b) { return std::atan2(a, b); });
}

// TD256, the double lane vector: see trimd/Scalar.h.
template<FPModel Mode = FPModel::Precise, typename Meta = void>
struct TD256 {
    using value_type = double;
    using meta = Meta;

    #if defined(TRIMD_HAS_UNALIGNED_REGISTERS)
    impl::UnalignedRegister<__m256d> data;
    #else
    __m256d data;
    #endif

    FORCE_INLINE TD256() :
        data{_mm256_setzero_pd()} {
    }

    explicit FORCE_INLINE TD256(__m256d value) :
        data{value} {
    }

    explicit FORCE_INLINE TD256(double value) :
        data{_mm256_set1_pd(value)} {
    }

    FORCE_INLINE TD256(double v1, double v2, double v3, double v4) :
        data{_mm256_setr_pd(v1, v2, v3, v4)} {
    }

    // Elements 0-1 from lo and 2-3 from hi, as fallback::T256{lo, hi} takes its halves: D256{lo, hi} in every TU.
    FORCE_INLINE TD256(const sse::TD128<Mode, Meta>& lo, const sse::TD128<Mode, Meta>& hi) :
        data{_mm256_insertf128_pd(_mm256_castpd128_pd256(lo.data), hi.data, 1)} {
    }

    static FORCE_INLINE TD256 fromAlignedSource(const double* source) {
        return TD256{_mm256_load_pd(source)};
    }

    static FORCE_INLINE TD256 fromUnalignedSource(const double* source) {
        return TD256{_mm256_loadu_pd(source)};
    }

    static FORCE_INLINE TD256 fromUnalignedSource(const float* source) {
        return TD256{_mm256_cvtps_pd(_mm_loadu_ps(source))};
    }

    static FORCE_INLINE TD256 loadSingleValue(const double* source) {
        return TD256{_mm256_setr_pd(*source, 0.0, 0.0, 0.0)};
    }

    FORCE_INLINE void alignedLoad(const double* source) {
        data = _mm256_load_pd(source);
    }

    FORCE_INLINE void unalignedLoad(const double* source) {
        data = _mm256_loadu_pd(source);
    }

    FORCE_INLINE void alignedStore(double* dest) const {
        _mm256_store_pd(dest, data);
    }

    FORCE_INLINE void unalignedStore(double* dest) const {
        _mm256_storeu_pd(dest, data);
    }

    FORCE_INLINE void unalignedStore(float* dest) const {
        _mm_storeu_ps(dest, _mm256_cvtpd_ps(data));
    }

    FORCE_INLINE void alignedStore(double* dest, const Mask<4, Meta>& mask) const {
    #ifdef TRIMD_ENABLE_AVX_MASKED_STORE_INSTRUCTION
        _mm256_maskstore_pd(impl::opaque(dest), _mm256_castpd_si256(convert<TD256>(mask).data), data);
    #else
        sse::TD128<Mode, Meta>{_mm256_castpd256_pd128(data)}.alignedStore(dest, Mask<2, Meta>{mask.data});
        sse::TD128<Mode, Meta>{_mm256_extractf128_pd(data, 1)}.alignedStore(dest + 2, Mask<2, Meta>{mask.data >> 2u});
    #endif  // TRIMD_ENABLE_AVX_MASKED_STORE_INSTRUCTION
    }

    FORCE_INLINE void unalignedStore(double* dest, const Mask<4, Meta>& mask) const {
        alignedStore(dest, mask);
    }

    // The four narrowed floats under the 128-bit vmaskmovps, whose mask tests the Mask's bits as the SSE float convert.
    FORCE_INLINE void unalignedStore(float* dest, const Mask<4, Meta>& mask) const {
    #ifdef TRIMD_ENABLE_AVX_MASKED_STORE_INSTRUCTION
        const __m128i lanes = _mm_setr_epi32(1, 2, 4, 8);
        const __m128i bits = _mm_and_si128(_mm_set1_epi32(static_cast<int>(mask.data)), lanes);
        _mm_maskstore_ps(impl::opaque(dest), _mm_cmpeq_epi32(bits, lanes), _mm256_cvtpd_ps(data));
    #else
        sse::TF128<Mode, 4, Meta>{_mm256_cvtpd_ps(data)}.unalignedStore(dest, Mask<4, Meta>{mask.data});
    #endif  // TRIMD_ENABLE_AVX_MASKED_STORE_INSTRUCTION
    }

    FORCE_INLINE double sum() const {
        // (d0 + d1) + (d2 + d3), the composites' tree.
        const __m128d lower = _mm256_castpd256_pd128(data);
        const __m128d upper = _mm256_extractf128_pd(data, 1);
        const __m128d pairs = _mm_add_pd(_mm_unpacklo_pd(lower, upper), _mm_unpackhi_pd(lower, upper));
        return _mm_cvtsd_f64(_mm_add_sd(pairs, _mm_unpackhi_pd(pairs, pairs)));
    }

    FORCE_INLINE TD256& operator+=(const TD256& rhs) {
        data = _mm256_add_pd(data, rhs.data);
        return *this;
    }

    FORCE_INLINE TD256& operator-=(const TD256& rhs) {
        data = _mm256_sub_pd(data, rhs.data);
        return *this;
    }

    FORCE_INLINE TD256& operator*=(const TD256& rhs) {
        data = _mm256_mul_pd(data, rhs.data);
        return *this;
    }

    FORCE_INLINE TD256& operator/=(const TD256& rhs) {
        data = _mm256_div_pd(data, rhs.data);
        return *this;
    }

    FORCE_INLINE TD256& operator&=(const TD256& rhs) {
        data = _mm256_and_pd(data, rhs.data);
        return *this;
    }

    FORCE_INLINE TD256& operator|=(const TD256& rhs) {
        data = _mm256_or_pd(data, rhs.data);
        return *this;
    }

    FORCE_INLINE TD256& operator^=(const TD256& rhs) {
        data = _mm256_xor_pd(data, rhs.data);
        return *this;
    }

    static constexpr FORCE_INLINE std::size_t size() {
        return 4u;
    }

    static constexpr FORCE_INLINE std::size_t alignment() {
        return alignof(__m256d);
    }

    static constexpr FORCE_INLINE FPModel model() {
        return Mode;
    }
};

template<FPModel Mode, typename Meta>
FORCE_INLINE TD256<Mode, Meta> operator==(const TD256<Mode, Meta>& lhs, const TD256<Mode, Meta>& rhs) {
    return TD256<Mode, Meta>{_mm256_cmp_pd(lhs.data, rhs.data, _CMP_EQ_OQ)};
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TD256<Mode, Meta> operator!=(const TD256<Mode, Meta>& lhs, const TD256<Mode, Meta>& rhs) {
    return TD256<Mode, Meta>{_mm256_cmp_pd(lhs.data, rhs.data, _CMP_NEQ_UQ)};
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TD256<Mode, Meta> operator<(const TD256<Mode, Meta>& lhs, const TD256<Mode, Meta>& rhs) {
    return TD256<Mode, Meta>{_mm256_cmp_pd(lhs.data, rhs.data, _CMP_LT_OQ)};
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TD256<Mode, Meta> operator<=(const TD256<Mode, Meta>& lhs, const TD256<Mode, Meta>& rhs) {
    return TD256<Mode, Meta>{_mm256_cmp_pd(lhs.data, rhs.data, _CMP_LE_OQ)};
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TD256<Mode, Meta> operator>(const TD256<Mode, Meta>& lhs, const TD256<Mode, Meta>& rhs) {
    return TD256<Mode, Meta>{_mm256_cmp_pd(lhs.data, rhs.data, _CMP_GT_OQ)};
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TD256<Mode, Meta> operator>=(const TD256<Mode, Meta>& lhs, const TD256<Mode, Meta>& rhs) {
    return TD256<Mode, Meta>{_mm256_cmp_pd(lhs.data, rhs.data, _CMP_GE_OQ)};
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TD256<Mode, Meta> operator+(const TD256<Mode, Meta>& lhs, const TD256<Mode, Meta>& rhs) {
    return TD256<Mode, Meta>(lhs) += rhs;
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TD256<Mode, Meta> operator-(const TD256<Mode, Meta>& lhs, const TD256<Mode, Meta>& rhs) {
    return TD256<Mode, Meta>(lhs) -= rhs;
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TD256<Mode, Meta> operator*(const TD256<Mode, Meta>& lhs, const TD256<Mode, Meta>& rhs) {
    return TD256<Mode, Meta>(lhs) *= rhs;
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TD256<Mode, Meta> operator/(const TD256<Mode, Meta>& lhs, const TD256<Mode, Meta>& rhs) {
    return TD256<Mode, Meta>(lhs) /= rhs;
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TD256<Mode, Meta> operator&(const TD256<Mode, Meta>& lhs, const TD256<Mode, Meta>& rhs) {
    return TD256<Mode, Meta>(lhs) &= rhs;
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TD256<Mode, Meta> operator|(const TD256<Mode, Meta>& lhs, const TD256<Mode, Meta>& rhs) {
    return TD256<Mode, Meta>(lhs) |= rhs;
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TD256<Mode, Meta> operator^(const TD256<Mode, Meta>& lhs, const TD256<Mode, Meta>& rhs) {
    return TD256<Mode, Meta>(lhs) ^= rhs;
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TD256<Mode, Meta> operator~(const TD256<Mode, Meta>& rhs) {
    return TD256<Mode, Meta>{_mm256_xor_pd(rhs.data, _mm256_castsi256_pd(_mm256_set1_epi32(-1)))};
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TD256<Mode, Meta> operator-(const TD256<Mode, Meta>& v) {
    return TD256<Mode, Meta>{_mm256_xor_pd(v.data, _mm256_set1_pd(-0.0))};
}

    #ifdef TRIMD_ENABLE_FMA
template<FPModel Mode, typename Meta>
TRIMD_TARGET_FMA TRIMD_TARGET_INLINE TD256<Mode, Meta> fma(const TD256<Mode, Meta>& a,
                                                           const TD256<Mode, Meta>& b,
                                                           const TD256<Mode, Meta>& c) {
    return TD256<Mode, Meta>{_mm256_fmadd_pd(a.data, b.data, c.data)};
}
    #else
template<FPModel Mode, typename Meta>
FORCE_INLINE TD256<Mode, Meta> fma(const TD256<Mode, Meta>& a, const TD256<Mode, Meta>& b, const TD256<Mode, Meta>& c) {
    return TD256<Mode, Meta>{_mm256_add_pd(_mm256_mul_pd(a.data, b.data), c.data)};
}
    #endif  // TRIMD_ENABLE_FMA

// rcp and rsqrt: see trimd/Scalar.h. AVX has no double estimate: the exact division.
template<FPModel Mode, typename Meta>
FORCE_INLINE TD256<Mode, Meta> rcp(const TD256<Mode, Meta>& rhs) {
    return TD256<Mode, Meta>{_mm256_div_pd(_mm256_set1_pd(1.0), rhs.data)};
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TD256<Mode, Meta>(min)(const TD256<Mode, Meta>& lhs, const TD256<Mode, Meta>& rhs) {
    return TD256<Mode, Meta>{_mm256_min_pd(lhs.data, rhs.data)};
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TD256<Mode, Meta>(max)(const TD256<Mode, Meta>& lhs, const TD256<Mode, Meta>& rhs) {
    return TD256<Mode, Meta>{_mm256_max_pd(lhs.data, rhs.data)};
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TD256<Mode, Meta> abs(const TD256<Mode, Meta>& rhs) {
    return TD256<Mode, Meta>{_mm256_andnot_pd(_mm256_set1_pd(-0.0), rhs.data)};
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TD256<Mode, Meta> andnot(const TD256<Mode, Meta>& lhs, const TD256<Mode, Meta>& rhs) {
    return TD256<Mode, Meta>{_mm256_andnot_pd(lhs.data, rhs.data)};
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TD256<Mode, Meta> rsqrt(const TD256<Mode, Meta>& rhs) {
    return TD256<Mode, Meta>{_mm256_div_pd(_mm256_set1_pd(1.0), _mm256_sqrt_pd(rhs.data))};
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TD256<Mode, Meta> select(const TD256<Mode, Meta>& condition,
                                      const TD256<Mode, Meta>& a,
                                      const TD256<Mode, Meta>& b) {
    return TD256<Mode, Meta>{_mm256_blendv_pd(b.data, a.data, condition.data)};
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TD256<Mode, Meta> copysign(const TD256<Mode, Meta>& magnitude, const TD256<Mode, Meta>& sign) {
    // Bitwise: select() on doubles picks whole lanes by the mask's sign bit, which would return sign unchanged.
    const TD256<Mode, Meta> signBit{-0.0};
    return (sign & signBit) | andnot(signBit, magnitude);
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TD256<Mode, Meta> sqrt(const TD256<Mode, Meta>& v) {
    return TD256<Mode, Meta>{_mm256_sqrt_pd(v.data)};
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TD256<Mode, Meta> sin(const TD256<Mode, Meta>& v) {
    return impl::apply(v, [](double x) { return std::sin(x); });
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TD256<Mode, Meta> cos(const TD256<Mode, Meta>& v) {
    return impl::apply(v, [](double x) { return std::cos(x); });
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TD256<Mode, Meta> asin(const TD256<Mode, Meta>& v) {
    return impl::apply(v, [](double x) { return std::asin(x); });
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TD256<Mode, Meta> acos(const TD256<Mode, Meta>& v) {
    return impl::apply(v, [](double x) { return std::acos(x); });
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TD256<Mode, Meta> atan2(const TD256<Mode, Meta>& y, const TD256<Mode, Meta>& x) {
    return impl::apply(y, x, [](double a, double b) { return std::atan2(a, b); });
}

using D256 = TD256<>;
using D256Fast = TD256<FPModel::Fast>;
using D512 = fallback::T512<D256>;
using D512Fast = fallback::T512<D256Fast>;

// TI256, the integer lane vector (see trimd/Scalar.h): the 256-bit integer arithmetic is AVX2, so with plain AVX the
// module has no integer vector and trimd::I256 is sse::I256, the composite of two sse::TI128, which TF256 converts to
// and from (impl::Convert below: the conversions themselves are AVX).
    #if defined(TRIMD_HAS_AVX2)
template<FPModel Mode = FPModel::Precise, typename Meta = void>
struct TI256 {
    using value_type = std::int32_t;
    using meta = Meta;

        #if defined(TRIMD_HAS_UNALIGNED_REGISTERS)
    impl::UnalignedRegister<__m256i> data;
        #else
    __m256i data;
        #endif

    FORCE_INLINE TI256() :
        data{_mm256_setzero_si256()} {
    }

    FORCE_INLINE explicit TI256(__m256i value) :
        data{value} {
    }

    FORCE_INLINE explicit TI256(value_type value) :
        TI256{_mm256_set1_epi32(value)} {
    }

    FORCE_INLINE TI256(value_type v1,
                       value_type v2,
                       value_type v3,
                       value_type v4,
                       value_type v5,
                       value_type v6,
                       value_type v7,
                       value_type v8) :
        data{} {
        data = _mm256_set_epi32(v8, v7, v6, v5, v4, v3, v2, v1);
    }

    // Elements 0-3 from lo and 4-7 from hi, as fallback::T256{lo, hi} takes its halves: I256{lo, hi} in every TU.
    FORCE_INLINE TI256(const sse::TI128<Mode, Meta>& lo, const sse::TI128<Mode, Meta>& hi) :
        data{_mm256_insertf128_si256(_mm256_castsi128_si256(lo.data), hi.data, 1)} {
    }

    static FORCE_INLINE TI256 fromAlignedSource(const value_type* source) {
        return TI256{_mm256_load_si256(reinterpret_cast<const __m256i*>(source))};
    }

    static FORCE_INLINE TI256 fromUnalignedSource(const value_type* source) {
        return TI256{_mm256_loadu_si256(reinterpret_cast<const __m256i*>(source))};
    }

    static FORCE_INLINE TI256 loadSingleValue(const value_type* source) {
        return TI256{_mm256_setr_epi32(*source, 0, 0, 0, 0, 0, 0, 0)};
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
        data = _mm256_load_si256(reinterpret_cast<const __m256i*>(source));
    }

    FORCE_INLINE void unalignedLoad(const value_type* source) {
        data = _mm256_loadu_si256(reinterpret_cast<const __m256i*>(source));
    }

    FORCE_INLINE void alignedStore(value_type* dest) const {
        _mm256_store_si256(reinterpret_cast<__m256i*>(dest), data);
    }

    FORCE_INLINE void unalignedStore(value_type* dest) const {
        _mm256_storeu_si256(reinterpret_cast<__m256i*>(dest), data);
    }

    FORCE_INLINE void alignedStore(value_type* dest, const Mask<8, Meta>& mask) const {
        #ifdef TRIMD_ENABLE_AVX_MASKED_STORE_INSTRUCTION
        _mm256_maskstore_epi32(impl::opaque(dest), convert<TI256>(mask).data, data);
        #else
        sse::TI128<Mode, Meta>{_mm256_castsi256_si128(data)}.alignedStore(dest, Mask<4, Meta>{mask.data});
        sse::TI128<Mode, Meta>{_mm256_extracti128_si256(data, 1)}.alignedStore(dest + 4, Mask<4, Meta>{mask.data >> 4u});
        #endif  // TRIMD_ENABLE_AVX_MASKED_STORE_INSTRUCTION
    }

    FORCE_INLINE void unalignedStore(value_type* dest, const Mask<8, Meta>& mask) const {
        alignedStore(dest, mask);
    }

    // The two 128-bit halves added, then the SSE tree (wrap-around, as +).
    FORCE_INLINE value_type sum() const {
        const __m128i halves = _mm_add_epi32(_mm256_extracti128_si256(data, 1), _mm256_castsi256_si128(data));
        const __m128i pairs = _mm_add_epi32(halves, _mm_shuffle_epi32(halves, _MM_SHUFFLE(1, 0, 3, 2)));
        return _mm_cvtsi128_si32(_mm_add_epi32(pairs, _mm_shuffle_epi32(pairs, _MM_SHUFFLE(2, 3, 0, 1))));
    }

    FORCE_INLINE TI256& operator+=(const TI256& rhs) {
        data = _mm256_add_epi32(data, rhs.data);
        return *this;
    }

    FORCE_INLINE TI256& operator-=(const TI256& rhs) {
        data = _mm256_sub_epi32(data, rhs.data);
        return *this;
    }

    FORCE_INLINE TI256& operator&=(const TI256& rhs) {
        #if defined(TRIMD_HAS_MISCOMPILED_BROADCAST_BIT_OPERATIONS)
        data = _mm256_castps_si256(_mm256_and_ps(_mm256_castsi256_ps(data), _mm256_castsi256_ps(rhs.data)));
        #else
        data = _mm256_and_si256(data, rhs.data);
        #endif
        return *this;
    }

    FORCE_INLINE TI256& operator|=(const TI256& rhs) {
        #if defined(TRIMD_HAS_MISCOMPILED_BROADCAST_BIT_OPERATIONS)
        data = _mm256_castps_si256(_mm256_or_ps(_mm256_castsi256_ps(data), _mm256_castsi256_ps(rhs.data)));
        #else
        data = _mm256_or_si256(data, rhs.data);
        #endif
        return *this;
    }

    FORCE_INLINE TI256& operator^=(const TI256& rhs) {
        #if defined(TRIMD_HAS_MISCOMPILED_BROADCAST_BIT_OPERATIONS)
        data = _mm256_castps_si256(_mm256_xor_ps(_mm256_castsi256_ps(data), _mm256_castsi256_ps(rhs.data)));
        #else
        data = _mm256_xor_si256(data, rhs.data);
        #endif
        return *this;
    }

    static constexpr FORCE_INLINE std::size_t size() {
        return 8u;
    }

    static constexpr FORCE_INLINE std::size_t alignment() {
        return alignof(__m256i);
    }

    static constexpr FORCE_INLINE FPModel model() {
        return Mode;
    }
};

template<FPModel Mode, typename Meta>
FORCE_INLINE TI256<Mode, Meta> operator==(const TI256<Mode, Meta>& lhs, const TI256<Mode, Meta>& rhs) {
    return TI256<Mode, Meta>{_mm256_cmpeq_epi32(lhs.data, rhs.data)};
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TI256<Mode, Meta> operator!=(const TI256<Mode, Meta>& lhs, const TI256<Mode, Meta>& rhs) {
    return ~(lhs == rhs);
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TI256<Mode, Meta> operator<(const TI256<Mode, Meta>& lhs, const TI256<Mode, Meta>& rhs) {
    return TI256<Mode, Meta>{_mm256_cmpgt_epi32(rhs.data, lhs.data)};
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TI256<Mode, Meta> operator<=(const TI256<Mode, Meta>& lhs, const TI256<Mode, Meta>& rhs) {
    return ~(lhs > rhs);
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TI256<Mode, Meta> operator>(const TI256<Mode, Meta>& lhs, const TI256<Mode, Meta>& rhs) {
    return TI256<Mode, Meta>{_mm256_cmpgt_epi32(lhs.data, rhs.data)};
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TI256<Mode, Meta> operator>=(const TI256<Mode, Meta>& lhs, const TI256<Mode, Meta>& rhs) {
    return ~(lhs < rhs);
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TI256<Mode, Meta> operator+(const TI256<Mode, Meta>& lhs, const TI256<Mode, Meta>& rhs) {
    return TI256<Mode, Meta>(lhs) += rhs;
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TI256<Mode, Meta> operator-(const TI256<Mode, Meta>& lhs, const TI256<Mode, Meta>& rhs) {
    return TI256<Mode, Meta>(lhs) -= rhs;
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TI256<Mode, Meta> operator&(const TI256<Mode, Meta>& lhs, const TI256<Mode, Meta>& rhs) {
    return TI256<Mode, Meta>(lhs) &= rhs;
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TI256<Mode, Meta> operator|(const TI256<Mode, Meta>& lhs, const TI256<Mode, Meta>& rhs) {
    return TI256<Mode, Meta>(lhs) |= rhs;
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TI256<Mode, Meta> operator^(const TI256<Mode, Meta>& lhs, const TI256<Mode, Meta>& rhs) {
    return TI256<Mode, Meta>(lhs) ^= rhs;
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TI256<Mode, Meta> operator~(const TI256<Mode, Meta>& rhs) {
    return TI256<Mode, Meta>{_mm256_xor_si256(rhs.data, _mm256_set1_epi32(-1))};
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TI256<Mode, Meta> operator-(const TI256<Mode, Meta>& rhs) {
    return TI256<Mode, Meta>{_mm256_sub_epi32(_mm256_setzero_si256(), rhs.data)};
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TI256<Mode, Meta> andnot(const TI256<Mode, Meta>& lhs, const TI256<Mode, Meta>& rhs) {
    return TI256<Mode, Meta>{_mm256_andnot_si256(lhs.data, rhs.data)};
}

// The comparisons' masks applied by the byte blend (every byte of an all-ones lane has its sign bit set).
template<FPModel Mode, typename Meta>
FORCE_INLINE TI256<Mode, Meta> select(const TI256<Mode, Meta>& condition,
                                      const TI256<Mode, Meta>& a,
                                      const TI256<Mode, Meta>& b) {
    return TI256<Mode, Meta>{_mm256_blendv_epi8(b.data, a.data, condition.data)};
}

// abs(INT32_MIN) is INT32_MIN (two's complement).
template<FPModel Mode, typename Meta>
FORCE_INLINE TI256<Mode, Meta> abs(const TI256<Mode, Meta>& rhs) {
    return TI256<Mode, Meta>{_mm256_abs_epi32(rhs.data)};
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TI256<Mode, Meta>(min)(const TI256<Mode, Meta>& lhs, const TI256<Mode, Meta>& rhs) {
    return TI256<Mode, Meta>{_mm256_min_epi32(lhs.data, rhs.data)};
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TI256<Mode, Meta>(max)(const TI256<Mode, Meta>& lhs, const TI256<Mode, Meta>& rhs) {
    return TI256<Mode, Meta>{_mm256_max_epi32(lhs.data, rhs.data)};
}

// The 8 x 8 transpose is the float one on the casts (the lanes move, the bits do not).
template<FPModel Mode, typename Meta>
FORCE_INLINE void transpose(TI256<Mode, Meta>& row0,
                            TI256<Mode, Meta>& row1,
                            TI256<Mode, Meta>& row2,
                            TI256<Mode, Meta>& row3,
                            TI256<Mode, Meta>& row4,
                            TI256<Mode, Meta>& row5,
                            TI256<Mode, Meta>& row6,
                            TI256<Mode, Meta>& row7) {
    TF256<Mode, Meta> f0{_mm256_castsi256_ps(row0.data)};
    TF256<Mode, Meta> f1{_mm256_castsi256_ps(row1.data)};
    TF256<Mode, Meta> f2{_mm256_castsi256_ps(row2.data)};
    TF256<Mode, Meta> f3{_mm256_castsi256_ps(row3.data)};
    TF256<Mode, Meta> f4{_mm256_castsi256_ps(row4.data)};
    TF256<Mode, Meta> f5{_mm256_castsi256_ps(row5.data)};
    TF256<Mode, Meta> f6{_mm256_castsi256_ps(row6.data)};
    TF256<Mode, Meta> f7{_mm256_castsi256_ps(row7.data)};
    transpose(f0, f1, f2, f3, f4, f5, f6, f7);
    row0.data = _mm256_castps_si256(f0.data);
    row1.data = _mm256_castps_si256(f1.data);
    row2.data = _mm256_castps_si256(f2.data);
    row3.data = _mm256_castps_si256(f3.data);
    row4.data = _mm256_castps_si256(f4.data);
    row5.data = _mm256_castps_si256(f5.data);
    row6.data = _mm256_castps_si256(f6.data);
    row7.data = _mm256_castps_si256(f7.data);
}

template<typename TTarget, FPModel Mode, typename Meta>
FORCE_INLINE typename std::enable_if<std::is_same<TTarget, TI256<Mode, Meta>>::value, TTarget>::type
bitcast(const TF256<Mode, Meta>& source) {
    return TTarget{_mm256_castps_si256(source.data)};
}

template<typename TTarget, FPModel Mode, typename Meta>
FORCE_INLINE typename std::enable_if<std::is_same<TTarget, TF256<Mode, Meta>>::value, TTarget>::type
bitcast(const TI256<Mode, Meta>& source) {
    return TTarget{_mm256_castsi256_ps(source.data)};
}

using I256 = TI256<>;
using I256Fast = TI256<FPModel::Fast>;
using I512 = fallback::T512<I256>;
using I512Fast = fallback::T512<I256Fast>;
    #endif  // TRIMD_HAS_AVX2

}  // namespace avx

namespace impl {

// A one-lane value lives in a 128-bit register: the AVX vectors' one-lane form is the SSE module's.
template<FPModel Mode, typename Meta>
struct LaneOf<avx::TF256<Mode, Meta>> {
    using type = sse::TF128<Mode, 1, Meta>;
};

template<FPModel Mode, typename Meta>
struct Convert<Mask<8, Meta>, avx::TF256<Mode, Meta>> {
    static FORCE_INLINE Mask<8, Meta> convert(const avx::TF256<Mode, Meta>& source) {
        return Mask<8, Meta>{static_cast<std::uint32_t>(_mm256_movemask_ps(source.data))};
    }
};

// AVX has no 256-bit integer compare: each 128-bit half tests its lanes' bits as the SSE vectors do.
template<FPModel Mode, typename Meta>
struct Convert<avx::TF256<Mode, Meta>, Mask<8, Meta>> {
    static FORCE_INLINE avx::TF256<Mode, Meta> convert(const Mask<8, Meta>& source) {
        const __m128i lanes = _mm_setr_epi32(1, 2, 4, 8);
        const __m128i bits = _mm_set1_epi32(static_cast<int>(source.data));
        const __m128 low = _mm_castsi128_ps(_mm_cmpeq_epi32(_mm_and_si128(bits, lanes), lanes));
        const __m128 high = _mm_castsi128_ps(_mm_cmpeq_epi32(_mm_and_si128(_mm_srli_epi32(bits, 4), lanes), lanes));
        return avx::TF256<Mode, Meta>{_mm256_insertf128_ps(_mm256_castps128_ps256(low), high, 1)};
    }
};

template<FPModel Mode, typename Meta>
struct Convert<Mask<4, Meta>, avx::TD256<Mode, Meta>> {
    static FORCE_INLINE Mask<4, Meta> convert(const avx::TD256<Mode, Meta>& source) {
        return Mask<4, Meta>{static_cast<std::uint32_t>(_mm256_movemask_pd(source.data))};
    }
};

template<FPModel Mode, typename Meta>
struct Convert<avx::TD256<Mode, Meta>, Mask<4, Meta>> {
    static FORCE_INLINE avx::TD256<Mode, Meta> convert(const Mask<4, Meta>& source) {
        const __m128i lanes = _mm_setr_epi32(1, 1, 2, 2);
        const __m128i bits = _mm_set1_epi32(static_cast<int>(source.data));
        const __m128d low = _mm_castsi128_pd(_mm_cmpeq_epi32(_mm_and_si128(bits, lanes), lanes));
        const __m128d high = _mm_castsi128_pd(_mm_cmpeq_epi32(_mm_and_si128(_mm_srli_epi32(bits, 2), lanes), lanes));
        return avx::TD256<Mode, Meta>{_mm256_insertf128_pd(_mm256_castpd128_pd256(low), high, 1)};
    }
};

// The AVX float vector to and from the SSE composite that is trimd::I256 without AVX2: vcvttps2dq / vcvtdq2ps ymm,
// vextractf128 and vinsertf128 are AVX, so convert<I256>(F256) and convert<F256>(I256) compile in every AVX TU as
// bitcast<I256>(F256) does. With AVX2 trimd::I256 is the native TI256 and its pair follows; this one stays for the
// composite.
template<FPModel Mode, typename Meta>
struct Convert<fallback::T256<sse::TI128<Mode, Meta>>, avx::TF256<Mode, Meta>> {
    static FORCE_INLINE fallback::T256<sse::TI128<Mode, Meta>> convert(const avx::TF256<Mode, Meta>& source) {
        const __m256i truncated = _mm256_cvttps_epi32(source.data);
        return fallback::T256<sse::TI128<Mode, Meta>>{sse::TI128<Mode, Meta>{_mm256_castsi256_si128(truncated)},
                                                      sse::TI128<Mode, Meta>{_mm256_extractf128_si256(truncated, 1)}};
    }
};

template<FPModel Mode, typename Meta>
struct Convert<avx::TF256<Mode, Meta>, fallback::T256<sse::TI128<Mode, Meta>>> {
    static FORCE_INLINE avx::TF256<Mode, Meta> convert(const fallback::T256<sse::TI128<Mode, Meta>>& source) {
        const __m256i lanes = _mm256_insertf128_si256(_mm256_castsi128_si256(source.data1.data), source.data2.data, 1);
        return avx::TF256<Mode, Meta>{_mm256_cvtepi32_ps(lanes)};
    }
};

    #if defined(TRIMD_HAS_AVX2)
template<FPModel Mode, typename Meta>
struct Convert<Mask<8, Meta>, avx::TI256<Mode, Meta>> {
    static FORCE_INLINE Mask<8, Meta> convert(const avx::TI256<Mode, Meta>& source) {
        return Mask<8, Meta>{static_cast<std::uint32_t>(_mm256_movemask_ps(_mm256_castsi256_ps(source.data)))};
    }
};

// The 256-bit integer compare the float convert lacks tests every lane's bit at once.
template<FPModel Mode, typename Meta>
struct Convert<avx::TI256<Mode, Meta>, Mask<8, Meta>> {
    static FORCE_INLINE avx::TI256<Mode, Meta> convert(const Mask<8, Meta>& source) {
        const __m256i lanes = _mm256_setr_epi32(1, 2, 4, 8, 16, 32, 64, 128);
        return avx::TI256<Mode, Meta>{
            _mm256_cmpeq_epi32(_mm256_and_si256(_mm256_set1_epi32(static_cast<int>(source.data)), lanes), lanes)};
    }
};

template<FPModel Mode, typename Meta>
struct Convert<avx::TI256<Mode, Meta>, avx::TF256<Mode, Meta>> {
    static FORCE_INLINE avx::TI256<Mode, Meta> convert(const avx::TF256<Mode, Meta>& source) {
        return avx::TI256<Mode, Meta>{_mm256_cvttps_epi32(source.data)};
    }
};

template<FPModel Mode, typename Meta>
struct Convert<avx::TF256<Mode, Meta>, avx::TI256<Mode, Meta>> {
    static FORCE_INLINE avx::TF256<Mode, Meta> convert(const avx::TI256<Mode, Meta>& source) {
        return avx::TF256<Mode, Meta>{_mm256_cvtepi32_ps(source.data)};
    }
};
    #endif  // TRIMD_HAS_AVX2

}  // namespace impl

}  // namespace trimd

#endif  // TRIMD_ENABLE_AVX
