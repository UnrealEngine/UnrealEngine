// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#ifdef TRIMD_ENABLE_SSE
    #include "trimd/FPModel.h"
    #include "trimd/Fallback.h"
    #include "trimd/Macros.h"
    #include "trimd/Platform.h"
    #include "trimd/Scalar.h"
    #include "trimd/Shim.h"
    #include "trimd/Utils.h"

    #include <immintrin.h>

    #include <cstdint>
    #include <type_traits>

namespace trimd {

namespace sse {

// TF128 is parameterized on the FPModel tag for symbol-mangling purposes - see
// the note at the top of trimd/AVX.h. `using F128 = TF128<FPModel::Precise>` is
// the backwards-compatible alias, `using F128Fast = TF128<FPModel::Fast>` is the Fast-arm
// tag. Body is identical between the two instantiations; codegen difference
// comes from the TU's compile flags.
// `TF128<Mode, 1>` is the one-lane form a lane vector's `LaneOf` names under the SSE module: the element in lane 0 of
// the same register (the upper lanes zero after a load, unspecified after an operation), the shared body computing
// the arm's bits as the vector's lanes do, and the one-lane members: one float loaded and stored, `value()` the
// element and `sum()` lane 0, `size()` 1, `alignment()` the float's, no four-value constructor, no transpose.
template<FPModel Mode = FPModel::Precise, std::size_t Lanes = 4, typename Meta = void>
struct TF128 {
    static_assert(Lanes == 4 || Lanes == 1, "TF128 holds four lanes, or one as a lane vector's one-lane form");

    using value_type = float;
    using meta = Meta;
    using Count = impl::LaneCount<Lanes>;

    #if defined(TRIMD_HAS_UNALIGNED_REGISTERS)
    impl::UnalignedRegister<__m128> data;
    #else
    __m128 data;
    #endif

    FORCE_INLINE TF128() :
        data{_mm_setzero_ps()} {
    }

    FORCE_INLINE explicit TF128(__m128 v) :
        data{v} {
    }

    FORCE_INLINE explicit TF128(float v) :
        TF128{_mm_set1_ps(v)} {
    }

    template<std::size_t N = Lanes, typename = typename std::enable_if<N == 4>::type>
    FORCE_INLINE TF128(float v1, float v2, float v3, float v4) :
        data{_mm_set_ps(v4, v3, v2, v1)} {
    }

    static FORCE_INLINE TF128 fromAlignedSource(const float* source) {
        return TF128{loadAligned32(source, Count{})};
    }

    static FORCE_INLINE TF128 fromUnalignedSource(const float* source) {
        return TF128{loadUnaligned32(source, Count{})};
    }

    static FORCE_INLINE TF128 loadSingleValue(const float* source) {
        return TF128{_mm_load_ss(source)};
    }

    #ifdef TRIMD_ENABLE_F16C
    // The 16-bit members are defined out of class, where F16C is a per-function target (TRIMD_TARGET_F16C TRIMD_TARGET_INLINE).
    static TF128 fromAlignedSource(const std::uint16_t* source);
    static TF128 fromUnalignedSource(const std::uint16_t* source);
    static TF128 loadSingleValue(const std::uint16_t* source);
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
        data = loadAligned32(source, Count{});
    }

    FORCE_INLINE void unalignedLoad(const float* source) {
        data = loadUnaligned32(source, Count{});
    }

    FORCE_INLINE void alignedStore(float* dest) const {
        storeAligned32(dest, data, Count{});
    }

    FORCE_INLINE void unalignedStore(float* dest) const {
        storeUnaligned32(dest, data, Count{});
    }

    FORCE_INLINE void alignedStore(float* dest, const Mask<Lanes, Meta>& mask) const {
        store32(dest, data, mask, Count{});
    }

    FORCE_INLINE void unalignedStore(float* dest, const Mask<Lanes, Meta>& mask) const {
        store32(dest, data, mask, Count{});
    }

    #ifdef TRIMD_ENABLE_F16C
    void alignedLoad(const std::uint16_t* source);
    void unalignedLoad(const std::uint16_t* source);
    void alignedStore(std::uint16_t* dest) const;
    void unalignedStore(std::uint16_t* dest) const;
    void alignedStore(std::uint16_t* dest, const Mask<Lanes, Meta>& mask) const;
    void unalignedStore(std::uint16_t* dest, const Mask<Lanes, Meta>& mask) const;
    #endif  // TRIMD_ENABLE_F16C

    FORCE_INLINE float TRIMD_VECTORCALL sum() const {
        return sum(data, Count{});
    }

    template<std::size_t N = Lanes, typename = typename std::enable_if<N == 1>::type>
    FORCE_INLINE value_type TRIMD_VECTORCALL value() const {
        return _mm_cvtss_f32(data);
    }

    FORCE_INLINE TF128& operator+=(const TF128& rhs) {
        data = _mm_add_ps(data, rhs.data);
        return *this;
    }

    FORCE_INLINE TF128& operator-=(const TF128& rhs) {
        data = _mm_sub_ps(data, rhs.data);
        return *this;
    }

    FORCE_INLINE TF128& operator*=(const TF128& rhs) {
        data = _mm_mul_ps(data, rhs.data);
        return *this;
    }

    // Under TRIMD_ENABLE_FAST_DIVISION the reciprocal estimate refined by one Newton-Raphson step
    // (about 23 significant bits from rcpps's 12) multiplies instead of the IEEE quotient.
    FORCE_INLINE TF128& operator/=(const TF128& rhs) {
    #ifdef TRIMD_ENABLE_FAST_DIVISION
        const __m128 reciprocal0 = _mm_rcp_ps(rhs.data);
        const __m128 reciprocal1 = _mm_mul_ps(reciprocal0, _mm_sub_ps(_mm_set1_ps(2.0f), _mm_mul_ps(rhs.data, reciprocal0)));
        data = _mm_mul_ps(data, reciprocal1);
    #else
        data = _mm_div_ps(data, rhs.data);
    #endif  // TRIMD_ENABLE_FAST_DIVISION
        return *this;
    }

    FORCE_INLINE TF128& operator&=(const TF128& rhs) {
        data = _mm_and_ps(data, rhs.data);
        return *this;
    }

    FORCE_INLINE TF128& operator|=(const TF128& rhs) {
        data = _mm_or_ps(data, rhs.data);
        return *this;
    }

    FORCE_INLINE TF128& operator^=(const TF128& rhs) {
        data = _mm_xor_ps(data, rhs.data);
        return *this;
    }

    static constexpr FORCE_INLINE std::size_t size() {
        return Lanes;
    }

    static constexpr FORCE_INLINE std::size_t alignment() {
        return (Lanes == 1) ? sizeof(float) : alignof(__m128);
    }

    static constexpr FORCE_INLINE FPModel model() {
        return Mode;
    }

private:
    static FORCE_INLINE __m128 loadAligned32(const float* source, impl::LaneCount<4>) {
        return _mm_load_ps(source);
    }

    static FORCE_INLINE __m128 loadAligned32(const float* source, impl::LaneCount<1>) {
        return _mm_load_ss(source);
    }

    static FORCE_INLINE __m128 loadUnaligned32(const float* source, impl::LaneCount<4>) {
        return _mm_loadu_ps(source);
    }

    static FORCE_INLINE __m128 loadUnaligned32(const float* source, impl::LaneCount<1>) {
        return _mm_load_ss(source);
    }

    static FORCE_INLINE void storeAligned32(float* dest, __m128 value, impl::LaneCount<4>) {
        _mm_store_ps(dest, value);
    }

    static FORCE_INLINE void storeAligned32(float* dest, __m128 value, impl::LaneCount<1>) {
        _mm_store_ss(dest, value);
    }

    static FORCE_INLINE void storeUnaligned32(float* dest, __m128 value, impl::LaneCount<4>) {
        _mm_storeu_ps(dest, value);
    }

    static FORCE_INLINE void storeUnaligned32(float* dest, __m128 value, impl::LaneCount<1>) {
        _mm_store_ss(dest, value);
    }

    // Each set lane moved to lane 0 (SSE2 shuffles; the alignment is one float's) and stored alone.
    static FORCE_INLINE void store32(float* dest, __m128 value, const Mask<4, Meta>& mask, impl::LaneCount<4>) {
        if (mask.test(0u)) {
            _mm_store_ss(dest, value);
        }
        if (mask.test(1u)) {
            _mm_store_ss(dest + 1, _mm_shuffle_ps(value, value, _MM_SHUFFLE(1, 1, 1, 1)));
        }
        if (mask.test(2u)) {
            _mm_store_ss(dest + 2, _mm_movehl_ps(value, value));
        }
        if (mask.test(3u)) {
            _mm_store_ss(dest + 3, _mm_shuffle_ps(value, value, _MM_SHUFFLE(3, 3, 3, 3)));
        }
    }

    static FORCE_INLINE void store32(float* dest, __m128 value, const Mask<1, Meta>& mask, impl::LaneCount<1>) {
        if (mask.test(0u)) {
            _mm_store_ss(dest, value);
        }
    }

    static FORCE_INLINE float sum(__m128 value, impl::LaneCount<4>) {
    // The odd-lane duplicate is SSE3's movshdup; SSE2 shuffles it.
    #if defined(TRIMD_HAS_SSE3)
        __m128 temp = _mm_movehdup_ps(value);
    #else
        __m128 temp = _mm_shuffle_ps(value, value, _MM_SHUFFLE(3, 3, 1, 1));
    #endif
        __m128 result = _mm_add_ps(value, temp);
        temp = _mm_movehl_ps(temp, result);
        result = _mm_add_ss(result, temp);
        return _mm_cvtss_f32(result);
    }

    static FORCE_INLINE float TRIMD_VECTORCALL sum(__m128 value, impl::LaneCount<1>) {
        return _mm_cvtss_f32(value);
    }

    #ifdef TRIMD_ENABLE_F16C
    static __m128 loadAligned16(const std::uint16_t* source, impl::LaneCount<4>);
    static __m128 loadAligned16(const std::uint16_t* source, impl::LaneCount<1>);
    static __m128 loadUnaligned16(const std::uint16_t* source, impl::LaneCount<4>);
    static __m128 loadUnaligned16(const std::uint16_t* source, impl::LaneCount<1>);
    static void storeAligned16(std::uint16_t* dest, __m128 value, impl::LaneCount<4>);
    static void storeAligned16(std::uint16_t* dest, __m128 value, impl::LaneCount<1>);
    static void storeUnaligned16(std::uint16_t* dest, __m128 value, impl::LaneCount<4>);
    static void storeUnaligned16(std::uint16_t* dest, __m128 value, impl::LaneCount<1>);
    static void store16(std::uint16_t* dest, __m128 value, const Mask<4, Meta>& mask, impl::LaneCount<4>);
    static void store16(std::uint16_t* dest, __m128 value, const Mask<1, Meta>& mask, impl::LaneCount<1>);
    #endif  // TRIMD_ENABLE_F16C
};

// The Precise arm and the Fast arm.
using F128 = TF128<FPModel::Precise>;
using F128Fast = TF128<FPModel::Fast>;

    #ifdef TRIMD_ENABLE_F16C

template<FPModel Mode, std::size_t Lanes, typename Meta>
TRIMD_TARGET_F16C TRIMD_TARGET_INLINE __m128 TF128<Mode, Lanes, Meta>::loadAligned16(const std::uint16_t* source,
                                                                                     impl::LaneCount<4>) {
    return _mm_cvtph_ps(_mm_loadl_epi64(reinterpret_cast<const __m128i*>(source)));
}

template<FPModel Mode, std::size_t Lanes, typename Meta>
TRIMD_TARGET_F16C TRIMD_TARGET_INLINE __m128 TF128<Mode, Lanes, Meta>::loadAligned16(const std::uint16_t* source,
                                                                                     impl::LaneCount<1>) {
    return _mm_cvtph_ps(_mm_loadu_si16(source));
}

template<FPModel Mode, std::size_t Lanes, typename Meta>
TRIMD_TARGET_F16C TRIMD_TARGET_INLINE __m128 TF128<Mode, Lanes, Meta>::loadUnaligned16(const std::uint16_t* source,
                                                                                       impl::LaneCount<4>) {
    return _mm_cvtph_ps(_mm_loadu_si64(reinterpret_cast<const __m128i*>(source)));
}

template<FPModel Mode, std::size_t Lanes, typename Meta>
TRIMD_TARGET_F16C TRIMD_TARGET_INLINE __m128 TF128<Mode, Lanes, Meta>::loadUnaligned16(const std::uint16_t* source,
                                                                                       impl::LaneCount<1>) {
    return _mm_cvtph_ps(_mm_loadu_si16(source));
}

template<FPModel Mode, std::size_t Lanes, typename Meta>
TRIMD_TARGET_F16C TRIMD_TARGET_INLINE void TF128<Mode, Lanes, Meta>::storeAligned16(std::uint16_t* dest,
                                                                                    __m128 value,
                                                                                    impl::LaneCount<4>) {
    TRIMD_IGNORE_OLD_STYLE_CAST_PUSH
    TRIMD_IGNORE_USELESS_CAST_PUSH
    _mm_storel_epi64(reinterpret_cast<__m128i*>(dest), _mm_cvtps_ph(value, _MM_FROUND_CUR_DIRECTION));
    TRIMD_IGNORE_USELESS_CAST_POP
    TRIMD_IGNORE_OLD_STYLE_CAST_POP
}

template<FPModel Mode, std::size_t Lanes, typename Meta>
TRIMD_TARGET_F16C TRIMD_TARGET_INLINE void TF128<Mode, Lanes, Meta>::storeAligned16(std::uint16_t* dest,
                                                                                    __m128 value,
                                                                                    impl::LaneCount<1>) {
    TRIMD_IGNORE_OLD_STYLE_CAST_PUSH
    TRIMD_IGNORE_USELESS_CAST_PUSH
    dest[0] = static_cast<std::uint16_t>(_mm_extract_epi16(_mm_cvtps_ph(value, _MM_FROUND_CUR_DIRECTION), 0));
    TRIMD_IGNORE_USELESS_CAST_POP
    TRIMD_IGNORE_OLD_STYLE_CAST_POP
}

template<FPModel Mode, std::size_t Lanes, typename Meta>
TRIMD_TARGET_F16C TRIMD_TARGET_INLINE void TF128<Mode, Lanes, Meta>::storeUnaligned16(std::uint16_t* dest,
                                                                                      __m128 value,
                                                                                      impl::LaneCount<4>) {
    TRIMD_IGNORE_OLD_STYLE_CAST_PUSH
    TRIMD_IGNORE_USELESS_CAST_PUSH
    _mm_storeu_si64(reinterpret_cast<__m128i*>(dest), _mm_cvtps_ph(value, _MM_FROUND_CUR_DIRECTION));
    TRIMD_IGNORE_USELESS_CAST_POP
    TRIMD_IGNORE_OLD_STYLE_CAST_POP
}

template<FPModel Mode, std::size_t Lanes, typename Meta>
TRIMD_TARGET_F16C TRIMD_TARGET_INLINE void TF128<Mode, Lanes, Meta>::storeUnaligned16(std::uint16_t* dest,
                                                                                      __m128 value,
                                                                                      impl::LaneCount<1>) {
    storeAligned16(dest, value, impl::LaneCount<1>{});
}

template<FPModel Mode, std::size_t Lanes, typename Meta>
TRIMD_TARGET_F16C TRIMD_TARGET_INLINE void TF128<Mode, Lanes, Meta>::store16(std::uint16_t* dest,
                                                                             __m128 value,
                                                                             const Mask<4, Meta>& mask,
                                                                             impl::LaneCount<4>) {
    TRIMD_IGNORE_OLD_STYLE_CAST_PUSH
    TRIMD_IGNORE_USELESS_CAST_PUSH
    const __m128i halves = _mm_cvtps_ph(value, _MM_FROUND_CUR_DIRECTION);
    if (mask.test(0u)) {
        dest[0] = static_cast<std::uint16_t>(_mm_extract_epi16(halves, 0));
    }
    if (mask.test(1u)) {
        dest[1] = static_cast<std::uint16_t>(_mm_extract_epi16(halves, 1));
    }
    if (mask.test(2u)) {
        dest[2] = static_cast<std::uint16_t>(_mm_extract_epi16(halves, 2));
    }
    if (mask.test(3u)) {
        dest[3] = static_cast<std::uint16_t>(_mm_extract_epi16(halves, 3));
    }
    TRIMD_IGNORE_USELESS_CAST_POP
    TRIMD_IGNORE_OLD_STYLE_CAST_POP
}

template<FPModel Mode, std::size_t Lanes, typename Meta>
TRIMD_TARGET_F16C TRIMD_TARGET_INLINE void TF128<Mode, Lanes, Meta>::store16(std::uint16_t* dest,
                                                                             __m128 value,
                                                                             const Mask<1, Meta>& mask,
                                                                             impl::LaneCount<1>) {
    if (mask.test(0u)) {
        storeAligned16(dest, value, impl::LaneCount<1>{});
    }
}

template<FPModel Mode, std::size_t Lanes, typename Meta>
TRIMD_TARGET_F16C TRIMD_TARGET_INLINE TF128<Mode, Lanes, Meta>
TF128<Mode, Lanes, Meta>::fromAlignedSource(const std::uint16_t* source) {
    return TF128{loadAligned16(source, Count{})};
}

template<FPModel Mode, std::size_t Lanes, typename Meta>
TRIMD_TARGET_F16C TRIMD_TARGET_INLINE TF128<Mode, Lanes, Meta>
TF128<Mode, Lanes, Meta>::fromUnalignedSource(const std::uint16_t* source) {
    return TF128{loadUnaligned16(source, Count{})};
}

template<FPModel Mode, std::size_t Lanes, typename Meta>
TRIMD_TARGET_F16C TRIMD_TARGET_INLINE TF128<Mode, Lanes, Meta>
TF128<Mode, Lanes, Meta>::loadSingleValue(const std::uint16_t* source) {
    return TF128{_mm_cvtph_ps(_mm_loadu_si16(source))};
}

template<FPModel Mode, std::size_t Lanes, typename Meta>
TRIMD_TARGET_F16C TRIMD_TARGET_INLINE void TF128<Mode, Lanes, Meta>::alignedLoad(const std::uint16_t* source) {
    data = loadAligned16(source, Count{});
}

template<FPModel Mode, std::size_t Lanes, typename Meta>
TRIMD_TARGET_F16C TRIMD_TARGET_INLINE void TF128<Mode, Lanes, Meta>::unalignedLoad(const std::uint16_t* source) {
    data = loadUnaligned16(source, Count{});
}

template<FPModel Mode, std::size_t Lanes, typename Meta>
TRIMD_TARGET_F16C TRIMD_TARGET_INLINE void TF128<Mode, Lanes, Meta>::alignedStore(std::uint16_t* dest) const {
    storeAligned16(dest, data, Count{});
}

template<FPModel Mode, std::size_t Lanes, typename Meta>
TRIMD_TARGET_F16C TRIMD_TARGET_INLINE void TF128<Mode, Lanes, Meta>::unalignedStore(std::uint16_t* dest) const {
    storeUnaligned16(dest, data, Count{});
}

template<FPModel Mode, std::size_t Lanes, typename Meta>
TRIMD_TARGET_F16C TRIMD_TARGET_INLINE void TF128<Mode, Lanes, Meta>::alignedStore(std::uint16_t* dest,
                                                                                  const Mask<Lanes, Meta>& mask) const {
    store16(dest, data, mask, Count{});
}

template<FPModel Mode, std::size_t Lanes, typename Meta>
TRIMD_TARGET_F16C TRIMD_TARGET_INLINE void TF128<Mode, Lanes, Meta>::unalignedStore(std::uint16_t* dest,
                                                                                    const Mask<Lanes, Meta>& mask) const {
    store16(dest, data, mask, Count{});
}

    #endif  // TRIMD_ENABLE_F16C

template<FPModel Mode, std::size_t Lanes, typename Meta>
FORCE_INLINE TF128<Mode, Lanes, Meta> operator==(const TF128<Mode, Lanes, Meta>& lhs, const TF128<Mode, Lanes, Meta>& rhs) {
    return TF128<Mode, Lanes, Meta>{_mm_cmpeq_ps(lhs.data, rhs.data)};
}

template<FPModel Mode, std::size_t Lanes, typename Meta>
FORCE_INLINE TF128<Mode, Lanes, Meta> operator!=(const TF128<Mode, Lanes, Meta>& lhs, const TF128<Mode, Lanes, Meta>& rhs) {
    return TF128<Mode, Lanes, Meta>{_mm_cmpneq_ps(lhs.data, rhs.data)};
}

template<FPModel Mode, std::size_t Lanes, typename Meta>
FORCE_INLINE TF128<Mode, Lanes, Meta> operator<(const TF128<Mode, Lanes, Meta>& lhs, const TF128<Mode, Lanes, Meta>& rhs) {
    return TF128<Mode, Lanes, Meta>{_mm_cmplt_ps(lhs.data, rhs.data)};
}

template<FPModel Mode, std::size_t Lanes, typename Meta>
FORCE_INLINE TF128<Mode, Lanes, Meta> operator<=(const TF128<Mode, Lanes, Meta>& lhs, const TF128<Mode, Lanes, Meta>& rhs) {
    return TF128<Mode, Lanes, Meta>{_mm_cmple_ps(lhs.data, rhs.data)};
}

template<FPModel Mode, std::size_t Lanes, typename Meta>
FORCE_INLINE TF128<Mode, Lanes, Meta> operator>(const TF128<Mode, Lanes, Meta>& lhs, const TF128<Mode, Lanes, Meta>& rhs) {
    return TF128<Mode, Lanes, Meta>{_mm_cmpgt_ps(lhs.data, rhs.data)};
}

template<FPModel Mode, std::size_t Lanes, typename Meta>
FORCE_INLINE TF128<Mode, Lanes, Meta> operator>=(const TF128<Mode, Lanes, Meta>& lhs, const TF128<Mode, Lanes, Meta>& rhs) {
    return TF128<Mode, Lanes, Meta>{_mm_cmpge_ps(lhs.data, rhs.data)};
}

template<FPModel Mode, std::size_t Lanes, typename Meta>
FORCE_INLINE TF128<Mode, Lanes, Meta> operator+(const TF128<Mode, Lanes, Meta>& lhs, const TF128<Mode, Lanes, Meta>& rhs) {
    return TF128<Mode, Lanes, Meta>(lhs) += rhs;
}

template<FPModel Mode, std::size_t Lanes, typename Meta>
FORCE_INLINE TF128<Mode, Lanes, Meta> operator-(const TF128<Mode, Lanes, Meta>& lhs, const TF128<Mode, Lanes, Meta>& rhs) {
    return TF128<Mode, Lanes, Meta>(lhs) -= rhs;
}

template<FPModel Mode, std::size_t Lanes, typename Meta>
FORCE_INLINE TF128<Mode, Lanes, Meta> operator*(const TF128<Mode, Lanes, Meta>& lhs, const TF128<Mode, Lanes, Meta>& rhs) {
    return TF128<Mode, Lanes, Meta>(lhs) *= rhs;
}

template<FPModel Mode, std::size_t Lanes, typename Meta>
FORCE_INLINE TF128<Mode, Lanes, Meta> operator/(const TF128<Mode, Lanes, Meta>& lhs, const TF128<Mode, Lanes, Meta>& rhs) {
    return TF128<Mode, Lanes, Meta>(lhs) /= rhs;
}

template<FPModel Mode, std::size_t Lanes, typename Meta>
FORCE_INLINE TF128<Mode, Lanes, Meta> operator&(const TF128<Mode, Lanes, Meta>& lhs, const TF128<Mode, Lanes, Meta>& rhs) {
    return TF128<Mode, Lanes, Meta>(lhs) &= rhs;
}

template<FPModel Mode, std::size_t Lanes, typename Meta>
FORCE_INLINE TF128<Mode, Lanes, Meta> operator|(const TF128<Mode, Lanes, Meta>& lhs, const TF128<Mode, Lanes, Meta>& rhs) {
    return TF128<Mode, Lanes, Meta>(lhs) |= rhs;
}

template<FPModel Mode, std::size_t Lanes, typename Meta>
FORCE_INLINE TF128<Mode, Lanes, Meta> operator^(const TF128<Mode, Lanes, Meta>& lhs, const TF128<Mode, Lanes, Meta>& rhs) {
    return TF128<Mode, Lanes, Meta>(lhs) ^= rhs;
}

template<FPModel Mode, std::size_t Lanes, typename Meta>
FORCE_INLINE TF128<Mode, Lanes, Meta> operator~(const TF128<Mode, Lanes, Meta>& rhs) {
    static const auto ones = static_cast<int>(0xFFFFFFFF);
    TF128<Mode, Lanes, Meta> result{_mm_castsi128_ps(_mm_set1_epi32(ones))};
    return (result ^= rhs);
}

template<FPModel Mode, typename Meta>
FORCE_INLINE void transpose(TF128<Mode, 4, Meta>& row0,
                            TF128<Mode, 4, Meta>& row1,
                            TF128<Mode, 4, Meta>& row2,
                            TF128<Mode, 4, Meta>& row3) {
    _MM_TRANSPOSE4_PS(row0.data, row1.data, row2.data, row3.data);
}

    // See avx::fma for the FMA-availability contract.
    #ifdef TRIMD_ENABLE_FMA
template<FPModel Mode, std::size_t Lanes, typename Meta>
TRIMD_TARGET_FMA TRIMD_TARGET_INLINE TF128<Mode, Lanes, Meta> fma(const TF128<Mode, Lanes, Meta>& a,
                                                                  const TF128<Mode, Lanes, Meta>& b,
                                                                  const TF128<Mode, Lanes, Meta>& c) {
    return TF128<Mode, Lanes, Meta>{_mm_fmadd_ps(a.data, b.data, c.data)};
}
    #else
template<FPModel Mode, std::size_t Lanes, typename Meta>
FORCE_INLINE TF128<Mode, Lanes, Meta> fma(const TF128<Mode, Lanes, Meta>& a,
                                          const TF128<Mode, Lanes, Meta>& b,
                                          const TF128<Mode, Lanes, Meta>& c) {
    return TF128<Mode, Lanes, Meta>{_mm_add_ps(_mm_mul_ps(a.data, b.data), c.data)};
}
    #endif  // TRIMD_ENABLE_FMA

// rcp, min, max: see trimd/Scalar.h.
template<FPModel Mode, std::size_t Lanes, typename Meta>
FORCE_INLINE TF128<Mode, Lanes, Meta> rcp(const TF128<Mode, Lanes, Meta>& rhs) {
    return TF128<Mode, Lanes, Meta>{_mm_rcp_ps(rhs.data)};
}

template<FPModel Mode, std::size_t Lanes, typename Meta>
FORCE_INLINE TF128<Mode, Lanes, Meta>(min)(const TF128<Mode, Lanes, Meta>& lhs, const TF128<Mode, Lanes, Meta>& rhs) {
    return TF128<Mode, Lanes, Meta>{_mm_min_ps(lhs.data, rhs.data)};
}

template<FPModel Mode, std::size_t Lanes, typename Meta>
FORCE_INLINE TF128<Mode, Lanes, Meta>(max)(const TF128<Mode, Lanes, Meta>& lhs, const TF128<Mode, Lanes, Meta>& rhs) {
    return TF128<Mode, Lanes, Meta>{_mm_max_ps(lhs.data, rhs.data)};
}

template<FPModel Mode, std::size_t Lanes, typename Meta>
FORCE_INLINE TF128<Mode, Lanes, Meta> abs(const TF128<Mode, Lanes, Meta>& rhs) {
    const __m128 ABSMASK = _mm_castsi128_ps(_mm_set1_epi32(~(1 << 31)));
    return TF128<Mode, Lanes, Meta>{_mm_and_ps(ABSMASK, rhs.data)};
}

template<FPModel Mode, std::size_t Lanes, typename Meta>
FORCE_INLINE TF128<Mode, Lanes, Meta> andnot(const TF128<Mode, Lanes, Meta>& lhs, const TF128<Mode, Lanes, Meta>& rhs) {
    return TF128<Mode, Lanes, Meta>{_mm_andnot_ps(lhs.data, rhs.data)};
}

template<FPModel Mode, std::size_t Lanes, typename Meta>
FORCE_INLINE TF128<Mode, Lanes, Meta> rsqrt(const TF128<Mode, Lanes, Meta>& rhs) {
    #ifndef TRIMD_ENABLE_FAST_INVERSE_SQRT
    return TF128<Mode, Lanes, Meta>{_mm_rsqrt_ps(rhs.data)};
    #else
    const __m128i shifted = _mm_srli_epi32(_mm_castps_si128(rhs.data), 1);
    const __m128i subtracted = _mm_sub_epi32(_mm_set1_epi32(0x5f1ffff9), shifted);
    TF128<Mode, Lanes, Meta> result{_mm_castsi128_ps(subtracted)};
    result *= TF128<Mode, Lanes, Meta>{0.703952253f} * (TF128<Mode, Lanes, Meta>{2.38924456f} - rhs * result * result);
    return result;
    #endif  // TRIMD_ENABLE_FAST_INVERSE_SQRT
}

// With SSE4.1 in the target set the select is the blend instruction, which reads each mask element's sign bit (set in
// every mask the comparisons produce); copysign blends the sign bit itself, a mask of one bit.
template<FPModel Mode, std::size_t Lanes, typename Meta>
FORCE_INLINE TF128<Mode, Lanes, Meta> select(const TF128<Mode, Lanes, Meta>& condition,
                                             const TF128<Mode, Lanes, Meta>& a,
                                             const TF128<Mode, Lanes, Meta>& b) {
    #if defined(TRIMD_HAS_SSE4_1)
    return TF128<Mode, Lanes, Meta>{_mm_blendv_ps(b.data, a.data, condition.data)};
    #else
    return (condition & a) | andnot(condition, b);
    #endif
}

template<FPModel Mode, std::size_t Lanes, typename Meta>
FORCE_INLINE TF128<Mode, Lanes, Meta> copysign(const TF128<Mode, Lanes, Meta>& magnitude, const TF128<Mode, Lanes, Meta>& sign) {
    const TF128<Mode, Lanes, Meta> signBit{-0.0f};
    return (signBit & sign) | andnot(signBit, magnitude);
}

template<FPModel Mode, std::size_t Lanes, typename Meta>
FORCE_INLINE TF128<Mode, Lanes, Meta> sqrt(const TF128<Mode, Lanes, Meta>& v) {
    return TF128<Mode, Lanes, Meta>{_mm_sqrt_ps(v.data)};
}

template<FPModel Mode, std::size_t Lanes, typename Meta>
FORCE_INLINE TF128<Mode, Lanes, Meta> operator-(const TF128<Mode, Lanes, Meta>& v) {
    return v ^ TF128<Mode, Lanes, Meta>{-0.0f};
}

template<FPModel Mode, std::size_t Lanes, typename Meta>
FORCE_INLINE TF128<Mode, Lanes, Meta> sin(const TF128<Mode, Lanes, Meta>& v) {
    return impl::apply(v, [](float x) { return std::sin(x); });
}

template<FPModel Mode, std::size_t Lanes, typename Meta>
FORCE_INLINE TF128<Mode, Lanes, Meta> cos(const TF128<Mode, Lanes, Meta>& v) {
    return impl::apply(v, [](float x) { return std::cos(x); });
}

template<FPModel Mode, std::size_t Lanes, typename Meta>
FORCE_INLINE TF128<Mode, Lanes, Meta> asin(const TF128<Mode, Lanes, Meta>& v) {
    return impl::apply(v, [](float x) { return std::asin(x); });
}

template<FPModel Mode, std::size_t Lanes, typename Meta>
FORCE_INLINE TF128<Mode, Lanes, Meta> acos(const TF128<Mode, Lanes, Meta>& v) {
    return impl::apply(v, [](float x) { return std::acos(x); });
}

template<FPModel Mode, std::size_t Lanes, typename Meta>
FORCE_INLINE TF128<Mode, Lanes, Meta> atan2(const TF128<Mode, Lanes, Meta>& y, const TF128<Mode, Lanes, Meta>& x) {
    return impl::apply(y, x, [](float a, float b) { return std::atan2(a, b); });
}

// TD128, the double lane vector: see trimd/Scalar.h.
template<FPModel Mode = FPModel::Precise, typename Meta = void>
struct TD128 {
    using value_type = double;
    using meta = Meta;

    #if defined(TRIMD_HAS_UNALIGNED_REGISTERS)
    impl::UnalignedRegister<__m128d> data;
    #else
    __m128d data;
    #endif

    FORCE_INLINE TD128() :
        data{_mm_setzero_pd()} {
    }

    explicit FORCE_INLINE TD128(__m128d value) :
        data{value} {
    }

    explicit FORCE_INLINE TD128(double value) :
        data{_mm_set1_pd(value)} {
    }

    FORCE_INLINE TD128(double v1, double v2) :
        data{_mm_setr_pd(v1, v2)} {
    }

    static FORCE_INLINE TD128 fromAlignedSource(const double* source) {
        return TD128{_mm_load_pd(source)};
    }

    static FORCE_INLINE TD128 fromUnalignedSource(const double* source) {
        return TD128{_mm_loadu_pd(source)};
    }

    static FORCE_INLINE TD128 fromUnalignedSource(const float* source) {
        return TD128{_mm_cvtps_pd(_mm_castsi128_ps(_mm_loadu_si64(reinterpret_cast<const __m128i*>(source))))};
    }

    static FORCE_INLINE TD128 loadSingleValue(const double* source) {
        return TD128{_mm_load_sd(source)};
    }

    FORCE_INLINE void alignedLoad(const double* source) {
        data = _mm_load_pd(source);
    }

    FORCE_INLINE void unalignedLoad(const double* source) {
        data = _mm_loadu_pd(source);
    }

    FORCE_INLINE void alignedStore(double* dest) const {
        _mm_store_pd(dest, data);
    }

    FORCE_INLINE void unalignedStore(double* dest) const {
        _mm_storeu_pd(dest, data);
    }

    FORCE_INLINE void unalignedStore(float* dest) const {
        _mm_storeu_si64(reinterpret_cast<__m128i*>(dest), _mm_castps_si128(_mm_cvtpd_ps(data)));
    }

    FORCE_INLINE void alignedStore(double* dest, const Mask<2, Meta>& mask) const {
        if (mask.test(0u)) {
            _mm_store_sd(dest, data);
        }
        if (mask.test(1u)) {
            _mm_storeh_pd(dest + 1, data);
        }
    }

    FORCE_INLINE void unalignedStore(double* dest, const Mask<2, Meta>& mask) const {
        alignedStore(dest, mask);
    }

    FORCE_INLINE void unalignedStore(float* dest, const Mask<2, Meta>& mask) const {
        const __m128 narrowed = _mm_cvtpd_ps(data);
        if (mask.test(0u)) {
            _mm_store_ss(dest, narrowed);
        }
        if (mask.test(1u)) {
            _mm_store_ss(dest + 1, _mm_shuffle_ps(narrowed, narrowed, _MM_SHUFFLE(1, 1, 1, 1)));
        }
    }

    FORCE_INLINE double sum() const {
        return _mm_cvtsd_f64(_mm_add_sd(data, _mm_unpackhi_pd(data, data)));
    }

    FORCE_INLINE TD128& operator+=(const TD128& rhs) {
        data = _mm_add_pd(data, rhs.data);
        return *this;
    }

    FORCE_INLINE TD128& operator-=(const TD128& rhs) {
        data = _mm_sub_pd(data, rhs.data);
        return *this;
    }

    FORCE_INLINE TD128& operator*=(const TD128& rhs) {
        data = _mm_mul_pd(data, rhs.data);
        return *this;
    }

    FORCE_INLINE TD128& operator/=(const TD128& rhs) {
        data = _mm_div_pd(data, rhs.data);
        return *this;
    }

    FORCE_INLINE TD128& operator&=(const TD128& rhs) {
        data = _mm_and_pd(data, rhs.data);
        return *this;
    }

    FORCE_INLINE TD128& operator|=(const TD128& rhs) {
        data = _mm_or_pd(data, rhs.data);
        return *this;
    }

    FORCE_INLINE TD128& operator^=(const TD128& rhs) {
        data = _mm_xor_pd(data, rhs.data);
        return *this;
    }

    static constexpr FORCE_INLINE std::size_t size() {
        return 2u;
    }

    static constexpr FORCE_INLINE std::size_t alignment() {
        return alignof(__m128d);
    }

    static constexpr FORCE_INLINE FPModel model() {
        return Mode;
    }
};

template<FPModel Mode, typename Meta>
FORCE_INLINE TD128<Mode, Meta> operator==(const TD128<Mode, Meta>& lhs, const TD128<Mode, Meta>& rhs) {
    return TD128<Mode, Meta>{_mm_cmpeq_pd(lhs.data, rhs.data)};
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TD128<Mode, Meta> operator!=(const TD128<Mode, Meta>& lhs, const TD128<Mode, Meta>& rhs) {
    return TD128<Mode, Meta>{_mm_cmpneq_pd(lhs.data, rhs.data)};
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TD128<Mode, Meta> operator<(const TD128<Mode, Meta>& lhs, const TD128<Mode, Meta>& rhs) {
    return TD128<Mode, Meta>{_mm_cmplt_pd(lhs.data, rhs.data)};
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TD128<Mode, Meta> operator<=(const TD128<Mode, Meta>& lhs, const TD128<Mode, Meta>& rhs) {
    return TD128<Mode, Meta>{_mm_cmple_pd(lhs.data, rhs.data)};
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TD128<Mode, Meta> operator>(const TD128<Mode, Meta>& lhs, const TD128<Mode, Meta>& rhs) {
    return TD128<Mode, Meta>{_mm_cmpgt_pd(lhs.data, rhs.data)};
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TD128<Mode, Meta> operator>=(const TD128<Mode, Meta>& lhs, const TD128<Mode, Meta>& rhs) {
    return TD128<Mode, Meta>{_mm_cmpge_pd(lhs.data, rhs.data)};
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
    return TD128<Mode, Meta>{_mm_xor_pd(rhs.data, _mm_castsi128_pd(_mm_set1_epi32(-1)))};
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TD128<Mode, Meta> operator-(const TD128<Mode, Meta>& v) {
    return TD128<Mode, Meta>{_mm_xor_pd(v.data, _mm_set1_pd(-0.0))};
}

    #ifdef TRIMD_ENABLE_FMA
template<FPModel Mode, typename Meta>
TRIMD_TARGET_FMA TRIMD_TARGET_INLINE TD128<Mode, Meta> fma(const TD128<Mode, Meta>& a,
                                                           const TD128<Mode, Meta>& b,
                                                           const TD128<Mode, Meta>& c) {
    return TD128<Mode, Meta>{_mm_fmadd_pd(a.data, b.data, c.data)};
}
    #else
template<FPModel Mode, typename Meta>
FORCE_INLINE TD128<Mode, Meta> fma(const TD128<Mode, Meta>& a, const TD128<Mode, Meta>& b, const TD128<Mode, Meta>& c) {
    return TD128<Mode, Meta>{_mm_add_pd(_mm_mul_pd(a.data, b.data), c.data)};
}
    #endif  // TRIMD_ENABLE_FMA

// rcp and rsqrt: see trimd/Scalar.h. SSE has no double estimate: the exact division.
template<FPModel Mode, typename Meta>
FORCE_INLINE TD128<Mode, Meta> rcp(const TD128<Mode, Meta>& rhs) {
    return TD128<Mode, Meta>{_mm_div_pd(_mm_set1_pd(1.0), rhs.data)};
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TD128<Mode, Meta>(min)(const TD128<Mode, Meta>& lhs, const TD128<Mode, Meta>& rhs) {
    return TD128<Mode, Meta>{_mm_min_pd(lhs.data, rhs.data)};
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TD128<Mode, Meta>(max)(const TD128<Mode, Meta>& lhs, const TD128<Mode, Meta>& rhs) {
    return TD128<Mode, Meta>{_mm_max_pd(lhs.data, rhs.data)};
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TD128<Mode, Meta> abs(const TD128<Mode, Meta>& rhs) {
    return TD128<Mode, Meta>{_mm_andnot_pd(_mm_set1_pd(-0.0), rhs.data)};
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TD128<Mode, Meta> andnot(const TD128<Mode, Meta>& lhs, const TD128<Mode, Meta>& rhs) {
    return TD128<Mode, Meta>{_mm_andnot_pd(lhs.data, rhs.data)};
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TD128<Mode, Meta> rsqrt(const TD128<Mode, Meta>& rhs) {
    return TD128<Mode, Meta>{_mm_div_pd(_mm_set1_pd(1.0), _mm_sqrt_pd(rhs.data))};
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TD128<Mode, Meta> select(const TD128<Mode, Meta>& condition,
                                      const TD128<Mode, Meta>& a,
                                      const TD128<Mode, Meta>& b) {
    #if defined(TRIMD_HAS_SSE4_1)
    return TD128<Mode, Meta>{_mm_blendv_pd(b.data, a.data, condition.data)};
    #else
    return (condition & a) | andnot(condition, b);
    #endif
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TD128<Mode, Meta> copysign(const TD128<Mode, Meta>& magnitude, const TD128<Mode, Meta>& sign) {
    const TD128<Mode, Meta> signBit{-0.0};
    return (signBit & sign) | andnot(signBit, magnitude);
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TD128<Mode, Meta> sqrt(const TD128<Mode, Meta>& v) {
    return TD128<Mode, Meta>{_mm_sqrt_pd(v.data)};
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

// TI128, the integer lane vector: see trimd/Scalar.h.
template<FPModel Mode = FPModel::Precise, typename Meta = void>
struct TI128 {
    using value_type = std::int32_t;
    using meta = Meta;

    #if defined(TRIMD_HAS_UNALIGNED_REGISTERS)
    impl::UnalignedRegister<__m128i> data;
    #else
    __m128i data;
    #endif

    FORCE_INLINE TI128() :
        data{_mm_setzero_si128()} {
    }

    FORCE_INLINE explicit TI128(__m128i value) :
        data{value} {
    }

    FORCE_INLINE explicit TI128(value_type value) :
        TI128{_mm_set1_epi32(value)} {
    }

    FORCE_INLINE TI128(value_type v1, value_type v2, value_type v3, value_type v4) :
        data{} {
        data = _mm_set_epi32(v4, v3, v2, v1);
    }

    static FORCE_INLINE TI128 fromAlignedSource(const value_type* source) {
        return TI128{_mm_load_si128(reinterpret_cast<const __m128i*>(source))};
    }

    static FORCE_INLINE TI128 fromUnalignedSource(const value_type* source) {
        return TI128{_mm_loadu_si128(reinterpret_cast<const __m128i*>(source))};
    }

    static FORCE_INLINE TI128 loadSingleValue(const value_type* source) {
        return TI128{_mm_cvtsi32_si128(*source)};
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
        data = _mm_load_si128(reinterpret_cast<const __m128i*>(source));
    }

    FORCE_INLINE void unalignedLoad(const value_type* source) {
        data = _mm_loadu_si128(reinterpret_cast<const __m128i*>(source));
    }

    FORCE_INLINE void alignedStore(value_type* dest) const {
        _mm_store_si128(reinterpret_cast<__m128i*>(dest), data);
    }

    FORCE_INLINE void unalignedStore(value_type* dest) const {
        _mm_storeu_si128(reinterpret_cast<__m128i*>(dest), data);
    }

    FORCE_INLINE void alignedStore(value_type* dest, const Mask<4, Meta>& mask) const {
        if (mask.test(0u)) {
            dest[0] = _mm_cvtsi128_si32(data);
        }
        if (mask.test(1u)) {
            dest[1] = _mm_cvtsi128_si32(_mm_shuffle_epi32(data, _MM_SHUFFLE(1, 1, 1, 1)));
        }
        if (mask.test(2u)) {
            dest[2] = _mm_cvtsi128_si32(_mm_shuffle_epi32(data, _MM_SHUFFLE(2, 2, 2, 2)));
        }
        if (mask.test(3u)) {
            dest[3] = _mm_cvtsi128_si32(_mm_shuffle_epi32(data, _MM_SHUFFLE(3, 3, 3, 3)));
        }
    }

    FORCE_INLINE void unalignedStore(value_type* dest, const Mask<4, Meta>& mask) const {
        alignedStore(dest, mask);
    }

    // Lanes 0 + 2 and 1 + 3, then the two: two shuffles and two adds (wrap-around, as +), lane 0 out.
    FORCE_INLINE value_type sum() const {
        const __m128i pairs = _mm_add_epi32(data, _mm_shuffle_epi32(data, _MM_SHUFFLE(1, 0, 3, 2)));
        return _mm_cvtsi128_si32(_mm_add_epi32(pairs, _mm_shuffle_epi32(pairs, _MM_SHUFFLE(2, 3, 0, 1))));
    }

    FORCE_INLINE TI128& operator+=(const TI128& rhs) {
        data = _mm_add_epi32(data, rhs.data);
        return *this;
    }

    FORCE_INLINE TI128& operator-=(const TI128& rhs) {
        data = _mm_sub_epi32(data, rhs.data);
        return *this;
    }

    FORCE_INLINE TI128& operator&=(const TI128& rhs) {
    #if defined(TRIMD_HAS_MISCOMPILED_BROADCAST_BIT_OPERATIONS)
        data = _mm_castps_si128(_mm_and_ps(_mm_castsi128_ps(data), _mm_castsi128_ps(rhs.data)));
    #else
        data = _mm_and_si128(data, rhs.data);
    #endif
        return *this;
    }

    FORCE_INLINE TI128& operator|=(const TI128& rhs) {
    #if defined(TRIMD_HAS_MISCOMPILED_BROADCAST_BIT_OPERATIONS)
        data = _mm_castps_si128(_mm_or_ps(_mm_castsi128_ps(data), _mm_castsi128_ps(rhs.data)));
    #else
        data = _mm_or_si128(data, rhs.data);
    #endif
        return *this;
    }

    FORCE_INLINE TI128& operator^=(const TI128& rhs) {
    #if defined(TRIMD_HAS_MISCOMPILED_BROADCAST_BIT_OPERATIONS)
        data = _mm_castps_si128(_mm_xor_ps(_mm_castsi128_ps(data), _mm_castsi128_ps(rhs.data)));
    #else
        data = _mm_xor_si128(data, rhs.data);
    #endif
        return *this;
    }

    static constexpr FORCE_INLINE std::size_t size() {
        return 4u;
    }

    static constexpr FORCE_INLINE std::size_t alignment() {
        return alignof(__m128i);
    }

    static constexpr FORCE_INLINE FPModel model() {
        return Mode;
    }
};

template<FPModel Mode, typename Meta>
FORCE_INLINE TI128<Mode, Meta> operator==(const TI128<Mode, Meta>& lhs, const TI128<Mode, Meta>& rhs) {
    return TI128<Mode, Meta>{_mm_cmpeq_epi32(lhs.data, rhs.data)};
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TI128<Mode, Meta> operator!=(const TI128<Mode, Meta>& lhs, const TI128<Mode, Meta>& rhs) {
    return ~(lhs == rhs);
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TI128<Mode, Meta> operator<(const TI128<Mode, Meta>& lhs, const TI128<Mode, Meta>& rhs) {
    return TI128<Mode, Meta>{_mm_cmplt_epi32(lhs.data, rhs.data)};
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TI128<Mode, Meta> operator<=(const TI128<Mode, Meta>& lhs, const TI128<Mode, Meta>& rhs) {
    return ~(lhs > rhs);
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TI128<Mode, Meta> operator>(const TI128<Mode, Meta>& lhs, const TI128<Mode, Meta>& rhs) {
    return TI128<Mode, Meta>{_mm_cmpgt_epi32(lhs.data, rhs.data)};
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TI128<Mode, Meta> operator>=(const TI128<Mode, Meta>& lhs, const TI128<Mode, Meta>& rhs) {
    return ~(lhs < rhs);
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TI128<Mode, Meta> operator+(const TI128<Mode, Meta>& lhs, const TI128<Mode, Meta>& rhs) {
    return TI128<Mode, Meta>(lhs) += rhs;
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TI128<Mode, Meta> operator-(const TI128<Mode, Meta>& lhs, const TI128<Mode, Meta>& rhs) {
    return TI128<Mode, Meta>(lhs) -= rhs;
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TI128<Mode, Meta> operator&(const TI128<Mode, Meta>& lhs, const TI128<Mode, Meta>& rhs) {
    return TI128<Mode, Meta>(lhs) &= rhs;
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TI128<Mode, Meta> operator|(const TI128<Mode, Meta>& lhs, const TI128<Mode, Meta>& rhs) {
    return TI128<Mode, Meta>(lhs) |= rhs;
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TI128<Mode, Meta> operator^(const TI128<Mode, Meta>& lhs, const TI128<Mode, Meta>& rhs) {
    return TI128<Mode, Meta>(lhs) ^= rhs;
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TI128<Mode, Meta> operator~(const TI128<Mode, Meta>& rhs) {
    return TI128<Mode, Meta>{_mm_xor_si128(rhs.data, _mm_set1_epi32(-1))};
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TI128<Mode, Meta> operator-(const TI128<Mode, Meta>& rhs) {
    return TI128<Mode, Meta>{_mm_sub_epi32(_mm_setzero_si128(), rhs.data)};
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TI128<Mode, Meta> andnot(const TI128<Mode, Meta>& lhs, const TI128<Mode, Meta>& rhs) {
    return TI128<Mode, Meta>{_mm_andnot_si128(lhs.data, rhs.data)};
}

// The comparisons' masks applied: SSE2 the and / andnot / or of the float select's SSE2 arm, SSE4.1 the byte blend
// (every byte of an all-ones lane has its sign bit set).
template<FPModel Mode, typename Meta>
FORCE_INLINE TI128<Mode, Meta> select(const TI128<Mode, Meta>& condition,
                                      const TI128<Mode, Meta>& a,
                                      const TI128<Mode, Meta>& b) {
    #if defined(TRIMD_HAS_SSE4_1)
    return TI128<Mode, Meta>{_mm_blendv_epi8(b.data, a.data, condition.data)};
    #else
    return (condition & a) | andnot(condition, b);
    #endif
}

// abs, min and max: SSE2 from the sign (srai / xor / sub) and from the compare with and / andnot / or; SSSE3's pabsd
// and SSE4.1's pminsd / pmaxsd behind the feature guards. abs(INT32_MIN) is INT32_MIN on every arm (two's complement).
template<FPModel Mode, typename Meta>
FORCE_INLINE TI128<Mode, Meta> abs(const TI128<Mode, Meta>& rhs) {
    #if defined(TRIMD_HAS_SSSE3)
    return TI128<Mode, Meta>{_mm_abs_epi32(rhs.data)};
    #else
    const __m128i sign = _mm_srai_epi32(rhs.data, 31);
    return TI128<Mode, Meta>{_mm_sub_epi32(_mm_xor_si128(rhs.data, sign), sign)};
    #endif
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TI128<Mode, Meta>(min)(const TI128<Mode, Meta>& lhs, const TI128<Mode, Meta>& rhs) {
    #if defined(TRIMD_HAS_SSE4_1)
    return TI128<Mode, Meta>{_mm_min_epi32(lhs.data, rhs.data)};
    #else
    const __m128i below = _mm_cmplt_epi32(lhs.data, rhs.data);
    return TI128<Mode, Meta>{_mm_or_si128(_mm_and_si128(below, lhs.data), _mm_andnot_si128(below, rhs.data))};
    #endif
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TI128<Mode, Meta>(max)(const TI128<Mode, Meta>& lhs, const TI128<Mode, Meta>& rhs) {
    #if defined(TRIMD_HAS_SSE4_1)
    return TI128<Mode, Meta>{_mm_max_epi32(lhs.data, rhs.data)};
    #else
    const __m128i above = _mm_cmpgt_epi32(lhs.data, rhs.data);
    return TI128<Mode, Meta>{_mm_or_si128(_mm_and_si128(above, lhs.data), _mm_andnot_si128(above, rhs.data))};
    #endif
}

// The 4 x 4 transpose from the 32-bit and 64-bit unpacks (SSE2).
template<FPModel Mode, typename Meta>
FORCE_INLINE void transpose(TI128<Mode, Meta>& row0, TI128<Mode, Meta>& row1, TI128<Mode, Meta>& row2, TI128<Mode, Meta>& row3) {
    const __m128i low01 = _mm_unpacklo_epi32(row0.data, row1.data);   // row0[0] row1[0] row0[1] row1[1]
    const __m128i high01 = _mm_unpackhi_epi32(row0.data, row1.data);  // row0[2] row1[2] row0[3] row1[3]
    const __m128i low23 = _mm_unpacklo_epi32(row2.data, row3.data);
    const __m128i high23 = _mm_unpackhi_epi32(row2.data, row3.data);
    row0.data = _mm_unpacklo_epi64(low01, low23);
    row1.data = _mm_unpackhi_epi64(low01, low23);
    row2.data = _mm_unpacklo_epi64(high01, high23);
    row3.data = _mm_unpackhi_epi64(high01, high23);
}

template<typename TTarget, FPModel Mode, typename Meta>
FORCE_INLINE typename std::enable_if<std::is_same<TTarget, TI128<Mode, Meta>>::value, TTarget>::type
bitcast(const TF128<Mode, 4, Meta>& source) {
    return TTarget{_mm_castps_si128(source.data)};
}

template<typename TTarget, FPModel Mode, typename Meta>
FORCE_INLINE typename std::enable_if<std::is_same<TTarget, TF128<Mode, 4, Meta>>::value, TTarget>::type
bitcast(const TI128<Mode, Meta>& source) {
    return TTarget{_mm_castsi128_ps(source.data)};
}

// The one-lane forms, LaneOf<TF128> = TF128<Mode, 1> and LaneOf<TI128> = scalar::T32<std::int32_t, Mode>: lane 0's bits.
template<typename TTarget, FPModel Mode, typename Meta>
FORCE_INLINE typename std::enable_if<std::is_same<TTarget, scalar::T32<std::int32_t, Mode, Meta>>::value, TTarget>::type
bitcast(const TF128<Mode, 1, Meta>& source) {
    return TTarget{_mm_cvtsi128_si32(_mm_castps_si128(source.data))};
}

template<typename TTarget, FPModel Mode, typename Meta>
FORCE_INLINE typename std::enable_if<std::is_same<TTarget, TF128<Mode, 1, Meta>>::value, TTarget>::type
bitcast(const scalar::T32<std::int32_t, Mode, Meta>& source) {
    return TTarget{_mm_castsi128_ps(_mm_cvtsi32_si128(source.data))};
}

using I128 = TI128<>;
using I128Fast = TI128<FPModel::Fast>;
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
using F256 = fallback::T256<F128>;
using F256Fast = fallback::T256<F128Fast>;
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

}  // namespace sse

namespace impl {

template<FPModel Mode, std::size_t Lanes, typename Meta>
struct LaneOf<sse::TF128<Mode, Lanes, Meta>> {
    using type = sse::TF128<Mode, 1, Meta>;
};

template<FPModel Mode, typename Meta>
struct Convert<sse::TI128<Mode, Meta>, sse::TF128<Mode, 4, Meta>> {
    static FORCE_INLINE sse::TI128<Mode, Meta> convert(const sse::TF128<Mode, 4, Meta>& source) {
        return sse::TI128<Mode, Meta>{_mm_cvttps_epi32(source.data)};
    }
};

template<FPModel Mode, typename Meta>
struct Convert<sse::TF128<Mode, 4, Meta>, sse::TI128<Mode, Meta>> {
    static FORCE_INLINE sse::TF128<Mode, 4, Meta> convert(const sse::TI128<Mode, Meta>& source) {
        return sse::TF128<Mode, 4, Meta>{_mm_cvtepi32_ps(source.data)};
    }
};

// The one-lane forms, LaneOf<TF128> = TF128<Mode, 1> and LaneOf<TI128> = scalar::T32<std::int32_t, Mode>: lane 0
// truncated (cvttss2si: INT32_MIN for NaN and out of range, as the four-lane cvttps2dq) and the integer into lane 0,
// the upper lanes zero.
template<FPModel Mode, typename Meta>
struct Convert<scalar::T32<std::int32_t, Mode, Meta>, sse::TF128<Mode, 1, Meta>> {
    static FORCE_INLINE scalar::T32<std::int32_t, Mode, Meta> convert(const sse::TF128<Mode, 1, Meta>& source) {
        return scalar::T32<std::int32_t, Mode, Meta>{_mm_cvttss_si32(source.data)};
    }
};

template<FPModel Mode, typename Meta>
struct Convert<sse::TF128<Mode, 1, Meta>, scalar::T32<std::int32_t, Mode, Meta>> {
    static FORCE_INLINE sse::TF128<Mode, 1, Meta> convert(const scalar::T32<std::int32_t, Mode, Meta>& source) {
        return sse::TF128<Mode, 1, Meta>{_mm_cvtsi32_ss(_mm_setzero_ps(), source.data)};
    }
};

// The one-lane form's Mask<1> is lane 0's bit (the Mask constructor clears the others).
template<FPModel Mode, std::size_t Lanes, typename Meta>
struct Convert<Mask<Lanes, Meta>, sse::TF128<Mode, Lanes, Meta>> {
    static FORCE_INLINE Mask<Lanes, Meta> convert(const sse::TF128<Mode, Lanes, Meta>& source) {
        return Mask<Lanes, Meta>{static_cast<std::uint32_t>(_mm_movemask_ps(source.data))};
    }
};

template<FPModel Mode, std::size_t Lanes, typename Meta>
struct Convert<sse::TF128<Mode, Lanes, Meta>, Mask<Lanes, Meta>> {
    static FORCE_INLINE sse::TF128<Mode, Lanes, Meta> convert(const Mask<Lanes, Meta>& source) {
        const __m128i lanes = _mm_setr_epi32(1, 2, 4, 8);
        const __m128i bits = _mm_and_si128(_mm_set1_epi32(static_cast<int>(source.data)), lanes);
        return sse::TF128<Mode, Lanes, Meta>{_mm_castsi128_ps(_mm_cmpeq_epi32(bits, lanes))};
    }
};

template<FPModel Mode, typename Meta>
struct Convert<Mask<4, Meta>, sse::TI128<Mode, Meta>> {
    static FORCE_INLINE Mask<4, Meta> convert(const sse::TI128<Mode, Meta>& source) {
        return Mask<4, Meta>{static_cast<std::uint32_t>(_mm_movemask_ps(_mm_castsi128_ps(source.data)))};
    }
};

template<FPModel Mode, typename Meta>
struct Convert<sse::TI128<Mode, Meta>, Mask<4, Meta>> {
    static FORCE_INLINE sse::TI128<Mode, Meta> convert(const Mask<4, Meta>& source) {
        const __m128i lanes = _mm_setr_epi32(1, 2, 4, 8);
        const __m128i bits = _mm_and_si128(_mm_set1_epi32(static_cast<int>(source.data)), lanes);
        return sse::TI128<Mode, Meta>{_mm_cmpeq_epi32(bits, lanes)};
    }
};

template<FPModel Mode, typename Meta>
struct Convert<Mask<2, Meta>, sse::TD128<Mode, Meta>> {
    static FORCE_INLINE Mask<2, Meta> convert(const sse::TD128<Mode, Meta>& source) {
        return Mask<2, Meta>{static_cast<std::uint32_t>(_mm_movemask_pd(source.data))};
    }
};

// Both 32-bit halves of a 64-bit lane test the lane's bit.
template<FPModel Mode, typename Meta>
struct Convert<sse::TD128<Mode, Meta>, Mask<2, Meta>> {
    static FORCE_INLINE sse::TD128<Mode, Meta> convert(const Mask<2, Meta>& source) {
        const __m128i lanes = _mm_setr_epi32(1, 1, 2, 2);
        const __m128i bits = _mm_and_si128(_mm_set1_epi32(static_cast<int>(source.data)), lanes);
        return sse::TD128<Mode, Meta>{_mm_castsi128_pd(_mm_cmpeq_epi32(bits, lanes))};
    }
};

}  // namespace impl

}  // namespace trimd

#endif  // TRIMD_ENABLE_SSE
