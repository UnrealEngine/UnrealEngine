// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#ifdef TRIMD_ENABLE_NEON
    #include "trimd/FPModel.h"
    #include "trimd/Fallback.h"
    #include "trimd/Macros.h"
    #include "trimd/Platform.h"
    #include "trimd/Scalar.h"
    #include "trimd/Shim.h"
    #include "trimd/Utils.h"

    #include <arm_neon.h>

    #include <cmath>
    #include <cstdint>
    #include <cstring>
    #include <limits>
    #include <type_traits>

namespace trimd {

namespace neon {

// See note at the top of trimd/AVX.h. TF128 carries the FPModel tag purely for
// symbol mangling so a single binary can host a strict-FP NEON arm and a
// `-ffp-contract=fast` NEON arm and runtime-dispatch between them. NEON's
// `vfmaq_f32` is part of mandatory AdvSIMD on aarch64; the Fast arm's additional
// gain is reassociation, not FMA itself.
// `TF128<Mode, 1>` is the one-lane form of the NEON module, lane 0 of the same register (zero above after a load,
// unspecified after an operation), the shared body and the one-lane members as in trimd/SSE.h. No lane vector's
// `LaneOf` names it: on the Cortex-A57 it measured slower than `scalar::T32` (gcc 13 and clang 18, a folded atan2's
// throughput 62 -> 104 ns and 67 -> 113 ns), the four-lane divide and square root and the lane moves costing more than
// the scalar lane's register moves, which on AArch64 stay inside the SIMD register file.
template<FPModel Mode = FPModel::Precise, std::size_t Lanes = 4, typename Meta = void>
struct TF128 {
    static_assert(Lanes == 4 || Lanes == 1, "TF128 holds four lanes, or one as a lane vector's one-lane form");

    using value_type = float;
    using meta = Meta;
    using Count = impl::LaneCount<Lanes>;

    float32x4_t data;

    FORCE_INLINE TF128() :
        data{vdupq_n_f32(0)} {
    }

    explicit FORCE_INLINE TF128(float32x4_t v) :
        data{v} {
    }

    explicit FORCE_INLINE TF128(float v) :
        TF128{vdupq_n_f32(v)} {
    }

    template<std::size_t N = Lanes, typename = typename std::enable_if<N == 4>::type>
    FORCE_INLINE TF128(float v1, float v2, float v3, float v4) {
        const float source[] = {v1, v2, v3, v4};
        data = vld1q_f32(source);
    }

    static FORCE_INLINE TF128 fromAlignedSource(const float* source) {
        return TF128{load32(source, Count{})};
    }

    static FORCE_INLINE TF128 fromUnalignedSource(const float* source) {
        return TF128{load32(source, Count{})};
    }

    static FORCE_INLINE TF128 loadSingleValue(const float* source) {
        return TF128{vsetq_lane_f32(*source, vdupq_n_f32(0), 0)};
    }

    #if defined(TRIMD_ENABLE_NEON_FP16) && defined(TRIMD_HAS_NEON_FP16_CONVERSION)
    // vcvt_f32_f16 / vcvt_f16_f32 (fcvtl / fcvtn) are base AArch64 AdvSIMD, so the half-float overloads carry no
    // +fp16 target attribute and inline into any caller.
    static FORCE_INLINE TF128 fromAlignedSource(const std::uint16_t* source) {
        return TF128{load16(source, Count{})};
    }

    static FORCE_INLINE TF128 fromUnalignedSource(const std::uint16_t* source) {
        return TF128{load16(source, Count{})};
    }

    static FORCE_INLINE TF128 loadSingleValue(const std::uint16_t* source) {
        float16_t value;
        std::memcpy(&value, source, sizeof(float16_t));
        return TF128{vcvt_f32_f16(vset_lane_f16(value, vdup_n_f16(float16_t{}), 0))};
    }
    #endif  // TRIMD_ENABLE_NEON_FP16 && TRIMD_HAS_NEON_FP16_CONVERSION

    template<typename T>
    static FORCE_INLINE void prefetchT0(const T* source) {
        prefetch_t0(source);
    }

    template<typename T>
    static FORCE_INLINE void prefetchT1(const T* source) {
        prefetch_t1(source);
    }

    template<typename T>
    static FORCE_INLINE void prefetchT2(const T* source) {
        prefetch_t2(source);
    }

    template<typename T>
    static FORCE_INLINE void prefetchNTA(const T* source) {
        prefetch_nta(source);
    }

    FORCE_INLINE void alignedLoad(const float* source) {
        data = load32(source, Count{});
    }

    FORCE_INLINE void unalignedLoad(const float* source) {
        data = load32(source, Count{});
    }

    FORCE_INLINE void alignedStore(float* dest) const {
        store32(dest, data, Count{});
    }

    FORCE_INLINE void unalignedStore(float* dest) const {
        store32(dest, data, Count{});
    }

    FORCE_INLINE void alignedStore(float* dest, const Mask<Lanes, Meta>& mask) const {
        store32(dest, data, mask, Count{});
    }

    FORCE_INLINE void unalignedStore(float* dest, const Mask<Lanes, Meta>& mask) const {
        store32(dest, data, mask, Count{});
    }

    #if defined(TRIMD_ENABLE_NEON_FP16) && defined(TRIMD_HAS_NEON_FP16_CONVERSION)
    FORCE_INLINE void alignedLoad(const std::uint16_t* source) {
        data = load16(source, Count{});
    }

    FORCE_INLINE void unalignedLoad(const std::uint16_t* source) {
        data = load16(source, Count{});
    }

    FORCE_INLINE void alignedStore(std::uint16_t* dest) const {
        store16(dest, data, Count{});
    }

    FORCE_INLINE void unalignedStore(std::uint16_t* dest) const {
        store16(dest, data, Count{});
    }

    FORCE_INLINE void alignedStore(std::uint16_t* dest, const Mask<Lanes, Meta>& mask) const {
        store16(dest, data, mask, Count{});
    }

    FORCE_INLINE void unalignedStore(std::uint16_t* dest, const Mask<Lanes, Meta>& mask) const {
        store16(dest, data, mask, Count{});
    }
    #endif  // TRIMD_ENABLE_NEON_FP16 && TRIMD_HAS_NEON_FP16_CONVERSION

    FORCE_INLINE float sum() const {
        return sum(data, Count{});
    }

    template<std::size_t N = Lanes, typename = typename std::enable_if<N == 1>::type>
    FORCE_INLINE value_type value() const {
        return vgetq_lane_f32(data, 0);
    }

    FORCE_INLINE TF128& operator+=(const TF128& rhs) {
        data = vaddq_f32(data, rhs.data);
        return *this;
    }

    FORCE_INLINE TF128& operator-=(const TF128& rhs) {
        data = vsubq_f32(data, rhs.data);
        return *this;
    }

    FORCE_INLINE TF128& operator*=(const TF128& rhs) {
        data = vmulq_f32(data, rhs.data);
        return *this;
    }

    // The IEEE quotient: AArch64 divides the vector, 32-bit ARM (no vector divide) divides lane by
    // lane. Under TRIMD_ENABLE_FAST_DIVISION the reciprocal estimate refined by one Newton-Raphson
    // step (about 16 significant bits from vrecpe's 8) multiplies instead.
    FORCE_INLINE TF128& operator/=(const TF128& rhs) {
    #ifdef TRIMD_ENABLE_FAST_DIVISION
        // reciprocal0 = 1 / rhs (initial estimate)
        const float32x4_t reciprocal0 = vrecpeq_f32(rhs.data);
        // Newton-Raphson step to refine the initial reciprocal estimate.
        // If accuracy is not enough, additional refinement steps may be added (as many as needed)
        // until desired accuracy is reached (just duplicate the below line).
        // reciprocal1 = reciprocal0 * (2.0 - (reciprocal0 * rhs))
        const float32x4_t reciprocal1 = vmulq_f32(reciprocal0, vrecpsq_f32(reciprocal0, rhs.data));
        // data = data * reciprocal1
        data = vmulq_f32(data, reciprocal1);
    #elif defined(TRIMD_PLATFORM_ARM64)
        data = vdivq_f32(data, rhs.data);
    #else
        float quotients[4];
        float divisors[4];
        vst1q_f32(quotients, data);
        vst1q_f32(divisors, rhs.data);
        for (int i = 0; i < 4; ++i) {
            quotients[i] /= divisors[i];
        }
        data = vld1q_f32(quotients);
    #endif
        return *this;
    }

    FORCE_INLINE TF128& operator&=(const TF128& rhs) {
        data = vreinterpretq_f32_u32(vandq_u32(vreinterpretq_u32_f32(data), vreinterpretq_u32_f32(rhs.data)));
        return *this;
    }

    FORCE_INLINE TF128& operator|=(const TF128& rhs) {
        data = vreinterpretq_f32_u32(vorrq_u32(vreinterpretq_u32_f32(data), vreinterpretq_u32_f32(rhs.data)));
        return *this;
    }

    FORCE_INLINE TF128& operator^=(const TF128& rhs) {
        data = vreinterpretq_f32_u32(veorq_u32(vreinterpretq_u32_f32(data), vreinterpretq_u32_f32(rhs.data)));
        return *this;
    }

    static constexpr FORCE_INLINE std::size_t size() {
        return Lanes;
    }

    static constexpr FORCE_INLINE std::size_t alignment() {
        return (Lanes == 1) ? sizeof(float) : alignof(float32x4_t);
    }

    static constexpr FORCE_INLINE FPModel model() {
        return Mode;
    }

private:
    static FORCE_INLINE float32x4_t load32(const float* source, impl::LaneCount<4>) {
        return vld1q_f32(source);
    }

    static FORCE_INLINE float32x4_t load32(const float* source, impl::LaneCount<1>) {
        return vsetq_lane_f32(*source, vdupq_n_f32(0), 0);
    }

    static FORCE_INLINE void store32(float* dest, float32x4_t value, impl::LaneCount<4>) {
        vst1q_f32(dest, value);
    }

    static FORCE_INLINE void store32(float* dest, float32x4_t value, impl::LaneCount<1>) {
        vst1q_lane_f32(dest, value, 0);
    }

    // The set lanes stored one by one (the lane store takes its lane as an immediate).
    static FORCE_INLINE void store32(float* dest, float32x4_t value, const Mask<4, Meta>& mask, impl::LaneCount<4>) {
        if (mask.test(0u)) {
            vst1q_lane_f32(dest, value, 0);
        }
        if (mask.test(1u)) {
            vst1q_lane_f32(dest + 1, value, 1);
        }
        if (mask.test(2u)) {
            vst1q_lane_f32(dest + 2, value, 2);
        }
        if (mask.test(3u)) {
            vst1q_lane_f32(dest + 3, value, 3);
        }
    }

    static FORCE_INLINE void store32(float* dest, float32x4_t value, const Mask<1, Meta>& mask, impl::LaneCount<1>) {
        if (mask.test(0u)) {
            vst1q_lane_f32(dest, value, 0);
        }
    }

    static FORCE_INLINE float sum(float32x4_t value, impl::LaneCount<4>) {
        const float32x2_t tmp = vadd_f32(vget_high_f32(value), vget_low_f32(value));
        return vget_lane_f32(vpadd_f32(tmp, tmp), 0);
    }

    static FORCE_INLINE float sum(float32x4_t value, impl::LaneCount<1>) {
        return vgetq_lane_f32(value, 0);
    }

    #if defined(TRIMD_ENABLE_NEON_FP16) && defined(TRIMD_HAS_NEON_FP16_CONVERSION)
    static FORCE_INLINE float32x4_t load16(const std::uint16_t* source, impl::LaneCount<4>) {
        return vcvt_f32_f16(vld1_f16(reinterpret_cast<const float16_t*>(source)));
    }

    static FORCE_INLINE float32x4_t load16(const std::uint16_t* source, impl::LaneCount<1>) {
        float16_t value;
        std::memcpy(&value, source, sizeof(float16_t));
        return vcvt_f32_f16(vset_lane_f16(value, vdup_n_f16(float16_t{}), 0));
    }

    static FORCE_INLINE void store16(std::uint16_t* dest, float32x4_t value, impl::LaneCount<4>) {
        vst1_f16(reinterpret_cast<float16_t*>(dest), vcvt_f16_f32(value));
    }

    static FORCE_INLINE void store16(std::uint16_t* dest, float32x4_t value, impl::LaneCount<1>) {
        vst1_lane_f16(reinterpret_cast<float16_t*>(dest), vcvt_f16_f32(value), 0);
    }

    static FORCE_INLINE void store16(std::uint16_t* dest, float32x4_t value, const Mask<4, Meta>& mask, impl::LaneCount<4>) {
        const float16x4_t halves = vcvt_f16_f32(value);
        if (mask.test(0u)) {
            vst1_lane_f16(reinterpret_cast<float16_t*>(dest), halves, 0);
        }
        if (mask.test(1u)) {
            vst1_lane_f16(reinterpret_cast<float16_t*>(dest + 1), halves, 1);
        }
        if (mask.test(2u)) {
            vst1_lane_f16(reinterpret_cast<float16_t*>(dest + 2), halves, 2);
        }
        if (mask.test(3u)) {
            vst1_lane_f16(reinterpret_cast<float16_t*>(dest + 3), halves, 3);
        }
    }

    static FORCE_INLINE void store16(std::uint16_t* dest, float32x4_t value, const Mask<1, Meta>& mask, impl::LaneCount<1>) {
        if (mask.test(0u)) {
            store16(dest, value, impl::LaneCount<1>{});
        }
    }
    #endif  // TRIMD_ENABLE_NEON_FP16 && TRIMD_HAS_NEON_FP16_CONVERSION
};

// The Precise arm and the Fast arm.
using F128 = TF128<FPModel::Precise>;
using F128Fast = TF128<FPModel::Fast>;

template<FPModel Mode, std::size_t Lanes, typename Meta>
FORCE_INLINE TF128<Mode, Lanes, Meta> operator==(const TF128<Mode, Lanes, Meta>& lhs, const TF128<Mode, Lanes, Meta>& rhs) {
    return TF128<Mode, Lanes, Meta>{vreinterpretq_f32_u32(vceqq_f32(lhs.data, rhs.data))};
}

template<FPModel Mode, std::size_t Lanes, typename Meta>
FORCE_INLINE TF128<Mode, Lanes, Meta> operator!=(const TF128<Mode, Lanes, Meta>& lhs, const TF128<Mode, Lanes, Meta>& rhs) {
    return TF128<Mode, Lanes, Meta>{vreinterpretq_f32_u32(vmvnq_u32(vceqq_f32(lhs.data, rhs.data)))};
}

template<FPModel Mode, std::size_t Lanes, typename Meta>
FORCE_INLINE TF128<Mode, Lanes, Meta> operator<(const TF128<Mode, Lanes, Meta>& lhs, const TF128<Mode, Lanes, Meta>& rhs) {
    return TF128<Mode, Lanes, Meta>{vreinterpretq_f32_u32(vcltq_f32(lhs.data, rhs.data))};
}

template<FPModel Mode, std::size_t Lanes, typename Meta>
FORCE_INLINE TF128<Mode, Lanes, Meta> operator<=(const TF128<Mode, Lanes, Meta>& lhs, const TF128<Mode, Lanes, Meta>& rhs) {
    return TF128<Mode, Lanes, Meta>{vreinterpretq_f32_u32(vcleq_f32(lhs.data, rhs.data))};
}

template<FPModel Mode, std::size_t Lanes, typename Meta>
FORCE_INLINE TF128<Mode, Lanes, Meta> operator>(const TF128<Mode, Lanes, Meta>& lhs, const TF128<Mode, Lanes, Meta>& rhs) {
    return TF128<Mode, Lanes, Meta>{vreinterpretq_f32_u32(vcgtq_f32(lhs.data, rhs.data))};
}

template<FPModel Mode, std::size_t Lanes, typename Meta>
FORCE_INLINE TF128<Mode, Lanes, Meta> operator>=(const TF128<Mode, Lanes, Meta>& lhs, const TF128<Mode, Lanes, Meta>& rhs) {
    return TF128<Mode, Lanes, Meta>{vreinterpretq_f32_u32(vcgeq_f32(lhs.data, rhs.data))};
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
    return TF128<Mode, Lanes, Meta>{vreinterpretq_f32_u32(vmvnq_u32(vreinterpretq_u32_f32(rhs.data)))};
}

template<FPModel Mode, typename Meta>
FORCE_INLINE void transpose(TF128<Mode, 4, Meta>& row0,
                            TF128<Mode, 4, Meta>& row1,
                            TF128<Mode, 4, Meta>& row2,
                            TF128<Mode, 4, Meta>& row3) {
    // row01 = [row0.x, row1.x, row0.z, row1.z], [row0.y, row1.y, row0.w, row1.w]
    float32x4x2_t row01 = vtrnq_f32(row0.data, row1.data);
    // row23 = [row2.x, row3.x, row2.z, row3.z], [row2.y, row3.y, row2.w, row3.w]
    float32x4x2_t row23 = vtrnq_f32(row2.data, row3.data);

    // row0 = row0.x, row1.x, row2.x, row3.x
    row0 = TF128<Mode, 4, Meta>{vcombine_f32(vget_low_f32(row01.val[0]), vget_low_f32(row23.val[0]))};
    // row1 = row0.y, row1.y, row2.y, row3.y
    row1 = TF128<Mode, 4, Meta>{vcombine_f32(vget_low_f32(row01.val[1]), vget_low_f32(row23.val[1]))};
    // row2 = row0.z, row1.z, row2.z, row3.z
    row2 = TF128<Mode, 4, Meta>{vcombine_f32(vget_high_f32(row01.val[0]), vget_high_f32(row23.val[0]))};
    // row3 = row0.w, row1.w, row2.w, row3.w
    row3 = TF128<Mode, 4, Meta>{vcombine_f32(vget_high_f32(row01.val[1]), vget_high_f32(row23.val[1]))};
}

    // Fused multiply-add via vfmaq_f32. Gated on TRIMD_ENABLE_FMA so the TU's
    // build wiring decides; on aarch64 the consumer should always enable it
    // (vfmaq_f32 is mandatory there), on ARMv7 only when `-mfpu=neon-vfpv4` /
    // `-mfpu=neon-fp-armv8` is in effect.
    #ifdef TRIMD_ENABLE_FMA
template<FPModel Mode, std::size_t Lanes, typename Meta>
FORCE_INLINE TF128<Mode, Lanes, Meta> fma(const TF128<Mode, Lanes, Meta>& a,
                                          const TF128<Mode, Lanes, Meta>& b,
                                          const TF128<Mode, Lanes, Meta>& c) {
    return TF128<Mode, Lanes, Meta>{vfmaq_f32(c.data, a.data, b.data)};
}
    #else
template<FPModel Mode, std::size_t Lanes, typename Meta>
FORCE_INLINE TF128<Mode, Lanes, Meta> fma(const TF128<Mode, Lanes, Meta>& a,
                                          const TF128<Mode, Lanes, Meta>& b,
                                          const TF128<Mode, Lanes, Meta>& c) {
    return TF128<Mode, Lanes, Meta>{vaddq_f32(vmulq_f32(a.data, b.data), c.data)};
}
    #endif  // TRIMD_ENABLE_FMA

// rcp, min, max: see trimd/Scalar.h. vminq_f32 / vmaxq_f32 propagate NaN and order -0 below +0,
// hence the select for x86's operand-order result.
template<FPModel Mode, std::size_t Lanes, typename Meta>
FORCE_INLINE TF128<Mode, Lanes, Meta> rcp(const TF128<Mode, Lanes, Meta>& rhs) {
    // vrecpe is good to about 8 bits; one Newton-Raphson step (vrecps = 2 - x * e) brings it to about 16. An infinite
    // estimate (a zero or a subnormal input) is returned as it is: its step, 2 - x * inf, is -inf, the wrong sign.
    const float32x4_t estimate = vrecpeq_f32(rhs.data);
    const float32x4_t refined = vmulq_f32(vrecpsq_f32(rhs.data, estimate), estimate);
    const uint32x4_t finite = vcltq_f32(vabsq_f32(estimate), vdupq_n_f32(std::numeric_limits<float>::infinity()));
    return TF128<Mode, Lanes, Meta>{vbslq_f32(finite, refined, estimate)};
}

template<FPModel Mode, std::size_t Lanes, typename Meta>
FORCE_INLINE TF128<Mode, Lanes, Meta>(min)(const TF128<Mode, Lanes, Meta>& lhs, const TF128<Mode, Lanes, Meta>& rhs) {
    return TF128<Mode, Lanes, Meta>{vbslq_f32(vcltq_f32(lhs.data, rhs.data), lhs.data, rhs.data)};
}

template<FPModel Mode, std::size_t Lanes, typename Meta>
FORCE_INLINE TF128<Mode, Lanes, Meta>(max)(const TF128<Mode, Lanes, Meta>& lhs, const TF128<Mode, Lanes, Meta>& rhs) {
    return TF128<Mode, Lanes, Meta>{vbslq_f32(vcgtq_f32(lhs.data, rhs.data), lhs.data, rhs.data)};
}

template<FPModel Mode, std::size_t Lanes, typename Meta>
FORCE_INLINE TF128<Mode, Lanes, Meta> abs(const TF128<Mode, Lanes, Meta>& rhs) {
    return TF128<Mode, Lanes, Meta>{vabsq_f32(rhs.data)};
}

template<FPModel Mode, std::size_t Lanes, typename Meta>
FORCE_INLINE TF128<Mode, Lanes, Meta> andnot(const TF128<Mode, Lanes, Meta>& lhs, const TF128<Mode, Lanes, Meta>& rhs) {
    return TF128<Mode, Lanes, Meta>{
        vreinterpretq_f32_u32(vbicq_u32(vreinterpretq_u32_f32(rhs.data), vreinterpretq_u32_f32(lhs.data)))};
}

template<FPModel Mode, std::size_t Lanes, typename Meta>
FORCE_INLINE TF128<Mode, Lanes, Meta> rsqrt(const TF128<Mode, Lanes, Meta>& rhs) {
    #ifndef TRIMD_ENABLE_FAST_INVERSE_SQRT
    const float32x4_t reciprocal0 = vrsqrteq_f32(rhs.data);
    const float32x4_t reciprocal1 = vmulq_f32(vrsqrtsq_f32(vmulq_f32(reciprocal0, reciprocal0), rhs.data), reciprocal0);
    return TF128<Mode, Lanes, Meta>{reciprocal1};
    #else
    const uint32x4_t shifted = vshrq_n_u32(vreinterpretq_u32_f32(rhs.data), 1);
    const uint32x4_t subtracted = vsubq_u32(vdupq_n_u32(0x5f1ffff9), shifted);
    TF128<Mode, Lanes, Meta> result{vreinterpretq_f32_u32(subtracted)};
    result *= TF128<Mode, Lanes, Meta>{0.703952253f} * (TF128<Mode, Lanes, Meta>{2.38924456f} - rhs * result * result);
    return result;
    #endif  // TRIMD_ENABLE_FAST_INVERSE_SQRT
}

template<FPModel Mode, std::size_t Lanes, typename Meta>
FORCE_INLINE TF128<Mode, Lanes, Meta> select(const TF128<Mode, Lanes, Meta>& condition,
                                             const TF128<Mode, Lanes, Meta>& a,
                                             const TF128<Mode, Lanes, Meta>& b) {
    return TF128<Mode, Lanes, Meta>{vbslq_f32(vreinterpretq_u32_f32(condition.data), a.data, b.data)};
}

template<FPModel Mode, std::size_t Lanes, typename Meta>
FORCE_INLINE TF128<Mode, Lanes, Meta> copysign(const TF128<Mode, Lanes, Meta>& magnitude, const TF128<Mode, Lanes, Meta>& sign) {
    return select(TF128<Mode, Lanes, Meta>{-0.0f}, sign, magnitude);
}

// AArch64 takes the vector square root; 32-bit ARM has none and goes lane by lane, as the division does.
template<FPModel Mode, std::size_t Lanes, typename Meta>
FORCE_INLINE TF128<Mode, Lanes, Meta> sqrt(const TF128<Mode, Lanes, Meta>& v) {
    #if defined(TRIMD_PLATFORM_ARM64)
    return TF128<Mode, Lanes, Meta>{vsqrtq_f32(v.data)};
    #else
    float values[4];
    vst1q_f32(values, v.data);
    for (int i = 0; i < 4; ++i) {
        values[i] = std::sqrt(values[i]);
    }
    return TF128<Mode, Lanes, Meta>{vld1q_f32(values)};
    #endif
}

template<FPModel Mode, std::size_t Lanes, typename Meta>
FORCE_INLINE TF128<Mode, Lanes, Meta> operator-(const TF128<Mode, Lanes, Meta>& v) {
    return TF128<Mode, Lanes, Meta>{vnegq_f32(v.data)};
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

// TD128, the double lane vector (see trimd/Scalar.h): float64x2_t is AArch64; 32-bit ARM uses the scalar module's.
    #if defined(TRIMD_PLATFORM_ARM64)
template<FPModel Mode = FPModel::Precise, typename Meta = void>
struct TD128 {
    using value_type = double;
    using meta = Meta;

    float64x2_t data;

    FORCE_INLINE TD128() :
        data{vdupq_n_f64(0.0)} {
    }

    explicit FORCE_INLINE TD128(float64x2_t value) :
        data{value} {
    }

    explicit FORCE_INLINE TD128(double value) :
        data{vdupq_n_f64(value)} {
    }

    FORCE_INLINE TD128(double v1, double v2) :
        data{vcombine_f64(vdup_n_f64(v1), vdup_n_f64(v2))} {
    }

    static FORCE_INLINE TD128 fromAlignedSource(const double* source) {
        return TD128{vld1q_f64(source)};
    }

    static FORCE_INLINE TD128 fromUnalignedSource(const double* source) {
        return TD128{vld1q_f64(source)};
    }

    static FORCE_INLINE TD128 fromUnalignedSource(const float* source) {
        return TD128{vcvt_f64_f32(vld1_f32(source))};
    }

    static FORCE_INLINE TD128 loadSingleValue(const double* source) {
        return TD128{vsetq_lane_f64(*source, vdupq_n_f64(0.0), 0)};
    }

    FORCE_INLINE void alignedLoad(const double* source) {
        data = vld1q_f64(source);
    }

    FORCE_INLINE void unalignedLoad(const double* source) {
        data = vld1q_f64(source);
    }

    FORCE_INLINE void alignedStore(double* dest) const {
        vst1q_f64(dest, data);
    }

    FORCE_INLINE void unalignedStore(double* dest) const {
        vst1q_f64(dest, data);
    }

    FORCE_INLINE void unalignedStore(float* dest) const {
        vst1_f32(dest, vcvt_f32_f64(data));
    }

    FORCE_INLINE void alignedStore(double* dest, const Mask<2, Meta>& mask) const {
        if (mask.test(0u)) {
            vst1q_lane_f64(dest, data, 0);
        }
        if (mask.test(1u)) {
            vst1q_lane_f64(dest + 1, data, 1);
        }
    }

    FORCE_INLINE void unalignedStore(double* dest, const Mask<2, Meta>& mask) const {
        alignedStore(dest, mask);
    }

    FORCE_INLINE void unalignedStore(float* dest, const Mask<2, Meta>& mask) const {
        const float32x2_t narrowed = vcvt_f32_f64(data);
        if (mask.test(0u)) {
            vst1_lane_f32(dest, narrowed, 0);
        }
        if (mask.test(1u)) {
            vst1_lane_f32(dest + 1, narrowed, 1);
        }
    }

    FORCE_INLINE double sum() const {
        return vgetq_lane_f64(data, 0) + vgetq_lane_f64(data, 1);
    }

    FORCE_INLINE TD128& operator+=(const TD128& rhs) {
        data = vaddq_f64(data, rhs.data);
        return *this;
    }

    FORCE_INLINE TD128& operator-=(const TD128& rhs) {
        data = vsubq_f64(data, rhs.data);
        return *this;
    }

    FORCE_INLINE TD128& operator*=(const TD128& rhs) {
        data = vmulq_f64(data, rhs.data);
        return *this;
    }

    FORCE_INLINE TD128& operator/=(const TD128& rhs) {
        data = vdivq_f64(data, rhs.data);
        return *this;
    }

    FORCE_INLINE TD128& operator&=(const TD128& rhs) {
        data = vreinterpretq_f64_u64(vandq_u64(vreinterpretq_u64_f64(data), vreinterpretq_u64_f64(rhs.data)));
        return *this;
    }

    FORCE_INLINE TD128& operator|=(const TD128& rhs) {
        data = vreinterpretq_f64_u64(vorrq_u64(vreinterpretq_u64_f64(data), vreinterpretq_u64_f64(rhs.data)));
        return *this;
    }

    FORCE_INLINE TD128& operator^=(const TD128& rhs) {
        data = vreinterpretq_f64_u64(veorq_u64(vreinterpretq_u64_f64(data), vreinterpretq_u64_f64(rhs.data)));
        return *this;
    }

    static constexpr FORCE_INLINE std::size_t size() {
        return 2u;
    }

    static constexpr FORCE_INLINE std::size_t alignment() {
        return alignof(float64x2_t);
    }

    static constexpr FORCE_INLINE FPModel model() {
        return Mode;
    }
};

template<FPModel Mode, typename Meta>
FORCE_INLINE TD128<Mode, Meta> operator==(const TD128<Mode, Meta>& lhs, const TD128<Mode, Meta>& rhs) {
    return TD128<Mode, Meta>{vreinterpretq_f64_u64(vceqq_f64(lhs.data, rhs.data))};
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TD128<Mode, Meta> operator!=(const TD128<Mode, Meta>& lhs, const TD128<Mode, Meta>& rhs) {
    return TD128<Mode, Meta>{vreinterpretq_f64_u32(vmvnq_u32(vreinterpretq_u32_u64(vceqq_f64(lhs.data, rhs.data))))};
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TD128<Mode, Meta> operator<(const TD128<Mode, Meta>& lhs, const TD128<Mode, Meta>& rhs) {
    return TD128<Mode, Meta>{vreinterpretq_f64_u64(vcltq_f64(lhs.data, rhs.data))};
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TD128<Mode, Meta> operator<=(const TD128<Mode, Meta>& lhs, const TD128<Mode, Meta>& rhs) {
    return TD128<Mode, Meta>{vreinterpretq_f64_u64(vcleq_f64(lhs.data, rhs.data))};
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TD128<Mode, Meta> operator>(const TD128<Mode, Meta>& lhs, const TD128<Mode, Meta>& rhs) {
    return TD128<Mode, Meta>{vreinterpretq_f64_u64(vcgtq_f64(lhs.data, rhs.data))};
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TD128<Mode, Meta> operator>=(const TD128<Mode, Meta>& lhs, const TD128<Mode, Meta>& rhs) {
    return TD128<Mode, Meta>{vreinterpretq_f64_u64(vcgeq_f64(lhs.data, rhs.data))};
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
    return TD128<Mode, Meta>{vreinterpretq_f64_u32(vmvnq_u32(vreinterpretq_u32_u64(vreinterpretq_u64_f64(rhs.data))))};
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TD128<Mode, Meta> operator-(const TD128<Mode, Meta>& v) {
    return TD128<Mode, Meta>{vnegq_f64(v.data)};
}

        #ifdef TRIMD_ENABLE_FMA
template<FPModel Mode, typename Meta>
FORCE_INLINE TD128<Mode, Meta> fma(const TD128<Mode, Meta>& a, const TD128<Mode, Meta>& b, const TD128<Mode, Meta>& c) {
    return TD128<Mode, Meta>{vfmaq_f64(c.data, a.data, b.data)};
}
        #else
template<FPModel Mode, typename Meta>
FORCE_INLINE TD128<Mode, Meta> fma(const TD128<Mode, Meta>& a, const TD128<Mode, Meta>& b, const TD128<Mode, Meta>& c) {
    return TD128<Mode, Meta>{vaddq_f64(vmulq_f64(a.data, b.data), c.data)};
}
        #endif  // TRIMD_ENABLE_FMA

// rcp and rsqrt: see trimd/Scalar.h. As the float forms: the estimate (about 8 bits) and one Newton-Raphson step. rcp
// skips the step where the estimate is infinite (a zero or a subnormal input), rsqrt where the estimate's square is (a
// zero or a subnormal input again): the step's product with an infinity would flip the sign.
template<FPModel Mode, typename Meta>
FORCE_INLINE TD128<Mode, Meta> rcp(const TD128<Mode, Meta>& rhs) {
    const float64x2_t estimate = vrecpeq_f64(rhs.data);
    const float64x2_t refined = vmulq_f64(vrecpsq_f64(rhs.data, estimate), estimate);
    const uint64x2_t finite = vcltq_f64(vabsq_f64(estimate), vdupq_n_f64(std::numeric_limits<double>::infinity()));
    return TD128<Mode, Meta>{vbslq_f64(finite, refined, estimate)};
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TD128<Mode, Meta>(min)(const TD128<Mode, Meta>& lhs, const TD128<Mode, Meta>& rhs) {
    return TD128<Mode, Meta>{vbslq_f64(vcltq_f64(lhs.data, rhs.data), lhs.data, rhs.data)};
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TD128<Mode, Meta>(max)(const TD128<Mode, Meta>& lhs, const TD128<Mode, Meta>& rhs) {
    return TD128<Mode, Meta>{vbslq_f64(vcgtq_f64(lhs.data, rhs.data), lhs.data, rhs.data)};
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TD128<Mode, Meta> abs(const TD128<Mode, Meta>& rhs) {
    return TD128<Mode, Meta>{vabsq_f64(rhs.data)};
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TD128<Mode, Meta> andnot(const TD128<Mode, Meta>& lhs, const TD128<Mode, Meta>& rhs) {
    return TD128<Mode, Meta>{vreinterpretq_f64_u64(vbicq_u64(vreinterpretq_u64_f64(rhs.data), vreinterpretq_u64_f64(lhs.data)))};
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TD128<Mode, Meta> rsqrt(const TD128<Mode, Meta>& rhs) {
    const float64x2_t estimate = vrsqrteq_f64(rhs.data);
    const float64x2_t squared = vmulq_f64(estimate, estimate);
    const float64x2_t refined = vmulq_f64(vrsqrtsq_f64(squared, rhs.data), estimate);
    const uint64x2_t finite = vcltq_f64(squared, vdupq_n_f64(std::numeric_limits<double>::infinity()));
    return TD128<Mode, Meta>{vbslq_f64(finite, refined, estimate)};
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TD128<Mode, Meta> select(const TD128<Mode, Meta>& condition,
                                      const TD128<Mode, Meta>& a,
                                      const TD128<Mode, Meta>& b) {
    return TD128<Mode, Meta>{vbslq_f64(vreinterpretq_u64_f64(condition.data), a.data, b.data)};
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TD128<Mode, Meta> copysign(const TD128<Mode, Meta>& magnitude, const TD128<Mode, Meta>& sign) {
    return select(TD128<Mode, Meta>{-0.0}, sign, magnitude);
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TD128<Mode, Meta> sqrt(const TD128<Mode, Meta>& v) {
    return TD128<Mode, Meta>{vsqrtq_f64(v.data)};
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

using D128 = TD128<>;
using D128Fast = TD128<FPModel::Fast>;
using D256 = fallback::T256<D128>;
using D256Fast = fallback::T256<D128Fast>;
using D512 = fallback::T512<D256>;
using D512Fast = fallback::T512<D256Fast>;
    #endif  // TRIMD_PLATFORM_ARM64

// TI128, the integer lane vector: see trimd/Scalar.h. + and - go through the unsigned instructions: GCC writes
// vaddq_s32 / vsubq_s32 / vnegq_s32 as signed vector arithmetic, whose wrap-around UBSan reports as overflow.
template<FPModel Mode = FPModel::Precise, typename Meta = void>
struct TI128 {
    using value_type = std::int32_t;
    using meta = Meta;

    int32x4_t data;

    FORCE_INLINE TI128() :
        data{vdupq_n_s32(0)} {
    }

    FORCE_INLINE explicit TI128(int32x4_t value) :
        data{value} {
    }

    FORCE_INLINE explicit TI128(value_type value) :
        TI128{vdupq_n_s32(value)} {
    }

    FORCE_INLINE TI128(value_type v1, value_type v2, value_type v3, value_type v4) :
        data{} {
        const value_type values[4] = {v1, v2, v3, v4};
        data = vld1q_s32(values);
    }

    static FORCE_INLINE TI128 fromAlignedSource(const value_type* source) {
        return TI128{vld1q_s32(source)};
    }

    static FORCE_INLINE TI128 fromUnalignedSource(const value_type* source) {
        return TI128{vld1q_s32(source)};
    }

    static FORCE_INLINE TI128 loadSingleValue(const value_type* source) {
        return TI128{vsetq_lane_s32(*source, vdupq_n_s32(0), 0)};
    }

    template<typename T>
    static FORCE_INLINE void prefetchT0(const T* source) {
        prefetch_t0(source);
    }

    template<typename T>
    static FORCE_INLINE void prefetchT1(const T* source) {
        prefetch_t1(source);
    }

    template<typename T>
    static FORCE_INLINE void prefetchT2(const T* source) {
        prefetch_t2(source);
    }

    template<typename T>
    static FORCE_INLINE void prefetchNTA(const T* source) {
        prefetch_nta(source);
    }

    FORCE_INLINE void alignedLoad(const value_type* source) {
        data = vld1q_s32(source);
    }

    FORCE_INLINE void unalignedLoad(const value_type* source) {
        data = vld1q_s32(source);
    }

    FORCE_INLINE void alignedStore(value_type* dest) const {
        vst1q_s32(dest, data);
    }

    FORCE_INLINE void unalignedStore(value_type* dest) const {
        vst1q_s32(dest, data);
    }

    FORCE_INLINE void alignedStore(value_type* dest, const Mask<4, Meta>& mask) const {
        if (mask.test(0u)) {
            vst1q_lane_s32(dest, data, 0);
        }
        if (mask.test(1u)) {
            vst1q_lane_s32(dest + 1, data, 1);
        }
        if (mask.test(2u)) {
            vst1q_lane_s32(dest + 2, data, 2);
        }
        if (mask.test(3u)) {
            vst1q_lane_s32(dest + 3, data, 3);
        }
    }

    FORCE_INLINE void unalignedStore(value_type* dest, const Mask<4, Meta>& mask) const {
        alignedStore(dest, mask);
    }

    // AArch64's across-vector add; 32-bit ARM pairs the halves and then the pair (unsigned, as + is: wrap-around).
    FORCE_INLINE value_type sum() const {
    #if defined(TRIMD_PLATFORM_ARM64)
        return vaddvq_s32(data);
    #else
        const uint32x2_t halves = vadd_u32(vreinterpret_u32_s32(vget_high_s32(data)), vreinterpret_u32_s32(vget_low_s32(data)));
        return vget_lane_s32(vreinterpret_s32_u32(vpadd_u32(halves, halves)), 0);
    #endif  // TRIMD_PLATFORM_ARM64
    }

    FORCE_INLINE TI128& operator+=(const TI128& rhs) {
        data = vreinterpretq_s32_u32(vaddq_u32(vreinterpretq_u32_s32(data), vreinterpretq_u32_s32(rhs.data)));
        return *this;
    }

    FORCE_INLINE TI128& operator-=(const TI128& rhs) {
        data = vreinterpretq_s32_u32(vsubq_u32(vreinterpretq_u32_s32(data), vreinterpretq_u32_s32(rhs.data)));
        return *this;
    }

    FORCE_INLINE TI128& operator&=(const TI128& rhs) {
        data = vandq_s32(data, rhs.data);
        return *this;
    }

    FORCE_INLINE TI128& operator|=(const TI128& rhs) {
        data = vorrq_s32(data, rhs.data);
        return *this;
    }

    FORCE_INLINE TI128& operator^=(const TI128& rhs) {
        data = veorq_s32(data, rhs.data);
        return *this;
    }

    static constexpr FORCE_INLINE std::size_t size() {
        return 4u;
    }

    static constexpr FORCE_INLINE std::size_t alignment() {
        return alignof(int32x4_t);
    }

    static constexpr FORCE_INLINE FPModel model() {
        return Mode;
    }
};

template<FPModel Mode, typename Meta>
FORCE_INLINE TI128<Mode, Meta> operator==(const TI128<Mode, Meta>& lhs, const TI128<Mode, Meta>& rhs) {
    return TI128<Mode, Meta>{vreinterpretq_s32_u32(vceqq_s32(lhs.data, rhs.data))};
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TI128<Mode, Meta> operator!=(const TI128<Mode, Meta>& lhs, const TI128<Mode, Meta>& rhs) {
    return ~(lhs == rhs);
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TI128<Mode, Meta> operator<(const TI128<Mode, Meta>& lhs, const TI128<Mode, Meta>& rhs) {
    return TI128<Mode, Meta>{vreinterpretq_s32_u32(vcltq_s32(lhs.data, rhs.data))};
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TI128<Mode, Meta> operator<=(const TI128<Mode, Meta>& lhs, const TI128<Mode, Meta>& rhs) {
    return TI128<Mode, Meta>{vreinterpretq_s32_u32(vcleq_s32(lhs.data, rhs.data))};
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TI128<Mode, Meta> operator>(const TI128<Mode, Meta>& lhs, const TI128<Mode, Meta>& rhs) {
    return TI128<Mode, Meta>{vreinterpretq_s32_u32(vcgtq_s32(lhs.data, rhs.data))};
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TI128<Mode, Meta> operator>=(const TI128<Mode, Meta>& lhs, const TI128<Mode, Meta>& rhs) {
    return TI128<Mode, Meta>{vreinterpretq_s32_u32(vcgeq_s32(lhs.data, rhs.data))};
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
    return TI128<Mode, Meta>{vmvnq_s32(rhs.data)};
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TI128<Mode, Meta> operator-(const TI128<Mode, Meta>& rhs) {
    return TI128<Mode, Meta>{vreinterpretq_s32_u32(vsubq_u32(vdupq_n_u32(0u), vreinterpretq_u32_s32(rhs.data)))};
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TI128<Mode, Meta> andnot(const TI128<Mode, Meta>& lhs, const TI128<Mode, Meta>& rhs) {
    return TI128<Mode, Meta>{vbicq_s32(rhs.data, lhs.data)};
}

// The comparisons' masks applied by the bit select.
template<FPModel Mode, typename Meta>
FORCE_INLINE TI128<Mode, Meta> select(const TI128<Mode, Meta>& condition,
                                      const TI128<Mode, Meta>& a,
                                      const TI128<Mode, Meta>& b) {
    return TI128<Mode, Meta>{vbslq_s32(vreinterpretq_u32_s32(condition.data), a.data, b.data)};
}

// abs(INT32_MIN) is INT32_MIN (two's complement).
template<FPModel Mode, typename Meta>
FORCE_INLINE TI128<Mode, Meta> abs(const TI128<Mode, Meta>& rhs) {
    return TI128<Mode, Meta>{vabsq_s32(rhs.data)};
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TI128<Mode, Meta>(min)(const TI128<Mode, Meta>& lhs, const TI128<Mode, Meta>& rhs) {
    return TI128<Mode, Meta>{vminq_s32(lhs.data, rhs.data)};
}

template<FPModel Mode, typename Meta>
FORCE_INLINE TI128<Mode, Meta>(max)(const TI128<Mode, Meta>& lhs, const TI128<Mode, Meta>& rhs) {
    return TI128<Mode, Meta>{vmaxq_s32(lhs.data, rhs.data)};
}

// The 4 x 4 transpose as the float one: two 2 x 2 transposes and the halves recombined.
template<FPModel Mode, typename Meta>
FORCE_INLINE void transpose(TI128<Mode, Meta>& row0, TI128<Mode, Meta>& row1, TI128<Mode, Meta>& row2, TI128<Mode, Meta>& row3) {
    // row01 = [row0.x, row1.x, row0.z, row1.z], [row0.y, row1.y, row0.w, row1.w]
    const int32x4x2_t row01 = vtrnq_s32(row0.data, row1.data);
    // row23 = [row2.x, row3.x, row2.z, row3.z], [row2.y, row3.y, row2.w, row3.w]
    const int32x4x2_t row23 = vtrnq_s32(row2.data, row3.data);
    row0 = TI128<Mode, Meta>{vcombine_s32(vget_low_s32(row01.val[0]), vget_low_s32(row23.val[0]))};
    row1 = TI128<Mode, Meta>{vcombine_s32(vget_low_s32(row01.val[1]), vget_low_s32(row23.val[1]))};
    row2 = TI128<Mode, Meta>{vcombine_s32(vget_high_s32(row01.val[0]), vget_high_s32(row23.val[0]))};
    row3 = TI128<Mode, Meta>{vcombine_s32(vget_high_s32(row01.val[1]), vget_high_s32(row23.val[1]))};
}

template<typename TTarget, FPModel Mode, typename Meta>
FORCE_INLINE typename std::enable_if<std::is_same<TTarget, TI128<Mode, Meta>>::value, TTarget>::type
bitcast(const TF128<Mode, 4, Meta>& source) {
    return TTarget{vreinterpretq_s32_f32(source.data)};
}

template<typename TTarget, FPModel Mode, typename Meta>
FORCE_INLINE typename std::enable_if<std::is_same<TTarget, TF128<Mode, 4, Meta>>::value, TTarget>::type
bitcast(const TI128<Mode, Meta>& source) {
    return TTarget{vreinterpretq_f32_s32(source.data)};
}

// The one-lane form, TF128<Mode, 1>, with the scalar integer lane, scalar::T32<std::int32_t, Mode>: lane 0's bits.
template<typename TTarget, FPModel Mode, typename Meta>
FORCE_INLINE typename std::enable_if<std::is_same<TTarget, scalar::T32<std::int32_t, Mode, Meta>>::value, TTarget>::type
bitcast(const TF128<Mode, 1, Meta>& source) {
    return TTarget{vgetq_lane_s32(vreinterpretq_s32_f32(source.data), 0)};
}

template<typename TTarget, FPModel Mode, typename Meta>
FORCE_INLINE typename std::enable_if<std::is_same<TTarget, TF128<Mode, 1, Meta>>::value, TTarget>::type
bitcast(const scalar::T32<std::int32_t, Mode, Meta>& source) {
    return TTarget{vreinterpretq_f32_s32(vsetq_lane_s32(source.data, vdupq_n_s32(0), 0))};
}

using I128 = TI128<>;
using I128Fast = TI128<FPModel::Fast>;
using I256 = fallback::T256<I128>;
using I256Fast = fallback::T256<I128Fast>;
using I512 = fallback::T512<I256>;
using I512Fast = fallback::T512<I256Fast>;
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

}  // namespace neon

namespace impl {

template<FPModel Mode, typename Meta>
struct Convert<neon::TI128<Mode, Meta>, neon::TF128<Mode, 4, Meta>> {
    static FORCE_INLINE neon::TI128<Mode, Meta> convert(const neon::TF128<Mode, 4, Meta>& source) {
        // vcvtq saturates and maps NaN to 0; x86 gives INT32_MIN for both. |x| < 2^31 is false for NaN.
        const uint32x4_t inRange = vcaltq_f32(source.data, vdupq_n_f32(2147483648.0f));
        return neon::TI128<Mode, Meta>{vbslq_s32(inRange, vcvtq_s32_f32(source.data), vdupq_n_s32(-2147483647 - 1))};
    }
};

template<FPModel Mode, typename Meta>
struct Convert<neon::TF128<Mode, 4, Meta>, neon::TI128<Mode, Meta>> {
    static FORCE_INLINE neon::TF128<Mode, 4, Meta> convert(const neon::TI128<Mode, Meta>& source) {
        return neon::TF128<Mode, 4, Meta>{vcvtq_f32_s32(source.data)};
    }
};

// The one-lane form, TF128<Mode, 1>, with the scalar integer lane, scalar::T32<std::int32_t, Mode>: lane 0 through the
// element conversion, and the integer into lane 0, the upper lanes zero.
template<FPModel Mode, typename Meta>
struct Convert<scalar::T32<std::int32_t, Mode, Meta>, neon::TF128<Mode, 1, Meta>> {
    static FORCE_INLINE scalar::T32<std::int32_t, Mode, Meta> convert(const neon::TF128<Mode, 1, Meta>& source) {
        return scalar::T32<std::int32_t, Mode, Meta>{Convert<std::int32_t, float>::convert(vgetq_lane_f32(source.data, 0))};
    }
};

template<FPModel Mode, typename Meta>
struct Convert<neon::TF128<Mode, 1, Meta>, scalar::T32<std::int32_t, Mode, Meta>> {
    static FORCE_INLINE neon::TF128<Mode, 1, Meta> convert(const scalar::T32<std::int32_t, Mode, Meta>& source) {
        return neon::TF128<Mode, 1, Meta>{vsetq_lane_f32(static_cast<float>(source.data), vdupq_n_f32(0.0f), 0)};
    }
};

// The one-lane form's Mask<1> is lane 0's bit (the Mask constructor clears the others).
template<FPModel Mode, std::size_t Lanes, typename Meta>
struct Convert<Mask<Lanes, Meta>, neon::TF128<Mode, Lanes, Meta>> {
    static FORCE_INLINE Mask<Lanes, Meta> convert(const neon::TF128<Mode, Lanes, Meta>& source) {
        const uint32x4_t signs = vshrq_n_u32(vreinterpretq_u32_f32(source.data), 31);
    #if defined(TRIMD_PLATFORM_ARM64)
        const std::int32_t shifts[4] = {0, 1, 2, 3};
        return Mask<Lanes, Meta>{vaddvq_u32(vshlq_u32(signs, vld1q_s32(shifts)))};
    #else
        return Mask<Lanes, Meta>{vgetq_lane_u32(signs, 0) | (vgetq_lane_u32(signs, 1) << 1u) | (vgetq_lane_u32(signs, 2) << 2u) |
                                 (vgetq_lane_u32(signs, 3) << 3u)};
    #endif
    }
};

template<FPModel Mode, std::size_t Lanes, typename Meta>
struct Convert<neon::TF128<Mode, Lanes, Meta>, Mask<Lanes, Meta>> {
    static FORCE_INLINE neon::TF128<Mode, Lanes, Meta> convert(const Mask<Lanes, Meta>& source) {
        const std::uint32_t lanes[4] = {1u, 2u, 4u, 8u};
        return neon::TF128<Mode, Lanes, Meta>{vreinterpretq_f32_u32(vtstq_u32(vdupq_n_u32(source.data), vld1q_u32(lanes)))};
    }
};

template<FPModel Mode, typename Meta>
struct Convert<Mask<4, Meta>, neon::TI128<Mode, Meta>> {
    static FORCE_INLINE Mask<4, Meta> convert(const neon::TI128<Mode, Meta>& source) {
        const uint32x4_t signs = vshrq_n_u32(vreinterpretq_u32_s32(source.data), 31);
    #if defined(TRIMD_PLATFORM_ARM64)
        const std::int32_t shifts[4] = {0, 1, 2, 3};
        return Mask<4, Meta>{vaddvq_u32(vshlq_u32(signs, vld1q_s32(shifts)))};
    #else
        return Mask<4, Meta>{vgetq_lane_u32(signs, 0) | (vgetq_lane_u32(signs, 1) << 1u) | (vgetq_lane_u32(signs, 2) << 2u) |
                             (vgetq_lane_u32(signs, 3) << 3u)};
    #endif
    }
};

template<FPModel Mode, typename Meta>
struct Convert<neon::TI128<Mode, Meta>, Mask<4, Meta>> {
    static FORCE_INLINE neon::TI128<Mode, Meta> convert(const Mask<4, Meta>& source) {
        const std::uint32_t lanes[4] = {1u, 2u, 4u, 8u};
        return neon::TI128<Mode, Meta>{vreinterpretq_s32_u32(vtstq_u32(vdupq_n_u32(source.data), vld1q_u32(lanes)))};
    }
};

    #if defined(TRIMD_PLATFORM_ARM64)
template<FPModel Mode, typename Meta>
struct Convert<Mask<2, Meta>, neon::TD128<Mode, Meta>> {
    static FORCE_INLINE Mask<2, Meta> convert(const neon::TD128<Mode, Meta>& source) {
        const uint64x2_t signs = vshrq_n_u64(vreinterpretq_u64_f64(source.data), 63);
        return Mask<2, Meta>{static_cast<std::uint32_t>(vgetq_lane_u64(signs, 0) | (vgetq_lane_u64(signs, 1) << 1u))};
    }
};

template<FPModel Mode, typename Meta>
struct Convert<neon::TD128<Mode, Meta>, Mask<2, Meta>> {
    static FORCE_INLINE neon::TD128<Mode, Meta> convert(const Mask<2, Meta>& source) {
        const std::uint64_t lanes[2] = {1u, 2u};
        return neon::TD128<Mode, Meta>{vreinterpretq_f64_u64(vtstq_u64(vdupq_n_u64(source.data), vld1q_u64(lanes)))};
    }
};
    #endif  // TRIMD_PLATFORM_ARM64

}  // namespace impl

}  // namespace trimd

#endif  // TRIMD_ENABLE_NEON
