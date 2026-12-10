// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "trimdtests/FPRegions.h"

#include "trimd/FPModel.h"

TRIMD_PRECISE_FP_BEGIN

#include "trimdtests/LaneValues.h"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <type_traits>
#include <vector>

TRIMD_IGNORE_GLOBAL_CONSTRUCTORS_PUSH

namespace {

template<typename TVec>
class FloatOpsTest : public ::testing::Test {};

TYPED_TEST_SUITE(FloatOpsTest, lanes::FloatTypes, );

std::uint32_t signBit(float value) {
    return trimd::bitcast<std::uint32_t>(value) >> 31u;
}

// min and max are x86's operand-order selections on every backend (NaN or two zeros give the right operand), to the bit.
TYPED_TEST(FloatOpsTest, MinMaxAreTheOperandOrderSelection) {
    using TVec = TypeParam;
    const std::vector<float> values = lanes::values<float>(61ul, 0x3141u);
    for (std::size_t first = 0ul; first < values.size(); ++first) {
        const TVec a = lanes::load<TVec>(values, first);
        const TVec b = lanes::load<TVec>(values, first * 5ul + 3ul);
        float lows[TVec::size()];
        float highs[TVec::size()];
        lanes::store(min(a, b), lows);
        lanes::store(max(a, b), highs);
        for (std::size_t i = 0ul; i < TVec::size(); ++i) {
            const float ai = values[(first + i) % values.size()];
            const float bi = values[(first * 5ul + 3ul + i) % values.size()];
            ASSERT_TRUE(lanes::sameBits(lows[i], ai < bi ? ai : bi)) << "min(" << ai << ", " << bi << ")";
            ASSERT_TRUE(lanes::sameBits(highs[i], ai > bi ? ai : bi)) << "max(" << ai << ", " << bi << ")";
        }
    }
}

// rcp: within 2^-11 relative in [2^-125, 2^125] (the loosest backend, rcpps, is 1.5 * 2^-12), the IEEE answer for the
// zeros, the infinities and NaN on every backend, and the input's sign outside the bound, where a SIMD estimate may
// flush to an infinity or a zero.
TYPED_TEST(FloatOpsTest, RcpIsTheReciprocalWithinTheEstimateBound) {
    using TVec = TypeParam;
    const std::vector<float> values = lanes::values<float>(257ul, 0x2718u);
    const double tolerance = std::ldexp(1.0, -11);
    for (std::size_t first = 0ul; first < values.size(); first += TVec::size()) {
        float reciprocals[TVec::size()];
        lanes::store(rcp(lanes::load<TVec>(values, first)), reciprocals);
        for (std::size_t i = 0ul; i < TVec::size(); ++i) {
            const float x = values[(first + i) % values.size()];
            const float r = reciprocals[i];
            if (std::isnan(x)) {
                ASSERT_TRUE(std::isnan(r)) << "rcp(NaN)";
            } else if (x == 0.0f) {
                ASSERT_TRUE(std::isinf(r) && signBit(r) == signBit(x)) << "rcp(" << x << ") = " << r;
            } else if (std::isinf(x)) {
                ASSERT_TRUE(r == 0.0f && signBit(r) == signBit(x)) << "rcp(" << x << ") = " << r;
            } else if (std::fabs(x) >= std::ldexp(1.0f, -125) && std::fabs(x) <= std::ldexp(1.0f, 125)) {
                const double exact = 1.0 / static_cast<double>(x);
                ASSERT_LE(std::fabs(static_cast<double>(r) - exact), tolerance * std::fabs(exact)) << "rcp(" << x << ")";
            } else {
                ASSERT_EQ(signBit(r), signBit(x)) << "rcp(" << x << ") = " << r;
            }
        }
    }
}

// convert<Mask<N>> reads every element's sign bit, of any value; the Mask's any, all and test agree with it on the
// comparisons' lanes, and convert back gives the all-ones lane where the bit is set and the zero lane where it is clear.
TYPED_TEST(FloatOpsTest, MaskIsTheSignBitsBothWays) {
    using TVec = TypeParam;
    using TMask = trimd::Mask<TVec::size()>;
    const std::vector<float> values = lanes::values<float>(61ul, 0x1618u);
    const std::uint32_t full = (1u << TVec::size()) - 1u;
    for (std::size_t first = 0ul; first < values.size(); ++first) {
        const TVec a = lanes::load<TVec>(values, first);
        const TVec b = lanes::load<TVec>(values, first * 3ul + 1ul);
        std::uint32_t signs = 0u;
        std::uint32_t less = 0u;
        std::uint32_t compared[6] = {};
        for (std::size_t i = 0ul; i < TVec::size(); ++i) {
            const float ai = values[(first + i) % values.size()];
            const float bi = values[(first * 3ul + 1ul + i) % values.size()];
            signs |= signBit(ai) << i;
            less |= static_cast<std::uint32_t>(ai < bi) << i;
            compared[0] |= static_cast<std::uint32_t>(ai == bi) << i;
            compared[1] |= static_cast<std::uint32_t>(ai != bi) << i;
            compared[2] |= static_cast<std::uint32_t>(ai < bi) << i;
            compared[3] |= static_cast<std::uint32_t>(ai <= bi) << i;
            compared[4] |= static_cast<std::uint32_t>(ai > bi) << i;
            compared[5] |= static_cast<std::uint32_t>(ai >= bi) << i;
        }
        const TVec comparisons[6] = {(a == b), (a != b), (a < b), (a <= b), (a > b), (a >= b)};
        for (std::size_t k = 0ul; k < 6ul; ++k) {
            const TMask comparisonMask = trimd::convert<TMask>(comparisons[k]);
            ASSERT_EQ(comparisonMask.data, compared[k]) << "comparison " << k;
            ASSERT_EQ(comparisonMask.data >> TVec::size(), 0u) << "comparison " << k;
        }
        const TMask lessMask = trimd::convert<TMask>(a < b);
        ASSERT_EQ(trimd::convert<TMask>(a).data, signs);
        ASSERT_EQ(lessMask.data, less);
        ASSERT_EQ(lessMask.any(), less != 0u);
        ASSERT_EQ(lessMask.all(), less == full);
        float lanesOfMask[TVec::size()];
        lanes::store(trimd::convert<TVec>(lessMask), lanesOfMask);
        for (std::size_t i = 0ul; i < TVec::size(); ++i) {
            const bool set = ((less >> i) & 1u) != 0u;
            ASSERT_EQ(lessMask.test(i), set);
            ASSERT_EQ(trimd::bitcast<std::uint32_t>(lanesOfMask[i]), set ? 0xFFFFFFFFu : 0u);
        }
    }
    const TVec zero{};
    const TVec ones = (zero == zero);
    ASSERT_FALSE(trimd::convert<TMask>(zero).any());
    ASSERT_FALSE(trimd::convert<TMask>(zero).all());
    ASSERT_TRUE(trimd::convert<TMask>(ones).any());
    ASSERT_TRUE(trimd::convert<TMask>(ones).all());
    ASSERT_EQ(trimd::convert<TMask>(ones).data, full);
    ASSERT_EQ(TMask{0xFFFFFFFFu}.data, full);
    ASSERT_EQ(TMask::size(), TVec::size());
}

// A one-lane vector's value() and sum() are its lane as a raw float; a wider vector has no value() and adds in sum().
template<typename TVec>
void extract(const TVec& v, std::uint32_t* bits, std::true_type) {
    const float lane[2] = {v.value(), v.sum()};
    std::memcpy(bits, lane, sizeof(lane));
}

template<typename TVec>
void extract(const TVec&, std::uint32_t*, std::false_type) {
}

TYPED_TEST(FloatOpsTest, BitOperationsKeepASignallingNaN) {
    if (x87FloatMath()) {
        GTEST_SKIP() << "an x87 load quiets a signalling NaN";
    }
    using TVec = TypeParam;
    constexpr std::size_t n = TVec::size();
    const std::uint32_t left[5] = {0x7F800000u, 0x7FA00123u, 0x00400000u, 0xFF800001u, 0x7FA00001u};
    const std::uint32_t right[5] = {0x00000001u, 0x7F800103u, 0x7FC00001u, 0x7F800003u, 0x80000000u};
    for (std::size_t shift = 0ul; shift < 5ul; ++shift) {
        std::uint32_t x[n];
        std::uint32_t y[n];
        std::uint32_t ones[n];
        std::uint32_t lane = {};
        for (std::size_t i = 0ul; i < n; ++i) {
            // The lane index in the low mantissa bits makes every lane's operand its own; the sign sources stay as
            // written, negative zero among them.
            x[i] = left[(i + shift) % 5u] ^ (lane << 4u);
            y[i] = right[(i + shift) % 5u];
            ++lane;
            ones[i] = ~std::uint32_t{0};
        }
        alignas(TVec::alignment()) float operands[3][n];
        std::memcpy(operands[0], x, sizeof(x));
        std::memcpy(operands[1], y, sizeof(y));
        std::memcpy(operands[2], ones, sizeof(ones));
        const TVec a = TVec::fromAlignedSource(operands[0]);
        const TVec b = TVec::fromAlignedSource(operands[1]);
        const TVec all = TVec::fromAlignedSource(operands[2]);
        float r[13][n];
        lanes::store(a | b, r[0]);
        lanes::store(a & b, r[1]);
        lanes::store(a ^ b, r[2]);
        lanes::store(~a, r[3]);
        lanes::store(andnot(a, b), r[4]);
        lanes::store(-a, r[5]);
        lanes::store(select(all, a, b), r[6]);
        lanes::store(select(TVec{}, a, b), r[7]);
        lanes::store(a, r[8]);
        // The lane as a by-value parameter.
        lanes::store(TVec{operands[0][0]}, r[9]);
        lanes::store(abs(a), r[10]);
        lanes::store(copysign(a, b), r[11]);
        lanes::store(copysign(b, a), r[12]);
        std::uint32_t results[13][n];
        std::memcpy(results, r, sizeof(r));
        for (std::size_t i = 0ul; i < n; ++i) {
            EXPECT_EQ(results[0][i], x[i] | y[i]);
            EXPECT_EQ(results[1][i], x[i] & y[i]);
            EXPECT_EQ(results[2][i], x[i] ^ y[i]);
            EXPECT_EQ(results[3][i], ~x[i]);
            EXPECT_EQ(results[4][i], ~x[i] & y[i]);
            EXPECT_EQ(results[5][i], x[i] ^ 0x80000000u);
            EXPECT_EQ(results[6][i], x[i]);
            EXPECT_EQ(results[7][i], y[i]);
            EXPECT_EQ(results[8][i], x[i]);
            EXPECT_EQ(results[9][i], x[0]);
            EXPECT_EQ(results[10][i], x[i] & 0x7FFFFFFFu);
            EXPECT_EQ(results[11][i], (x[i] & 0x7FFFFFFFu) | (y[i] & 0x80000000u));
            EXPECT_EQ(results[12][i], (y[i] & 0x7FFFFFFFu) | (x[i] & 0x80000000u));
            EXPECT_EQ(trimd::bitcast<std::uint32_t>(trimd::bitcast<float>(x[i])), x[i]);
        }
        std::uint32_t extracted[2] = {x[0], x[0]};
        extract(a, extracted, std::integral_constant<bool, n == 1ul>{});
        EXPECT_EQ(extracted[0], x[0]);
        EXPECT_EQ(extracted[1], x[0]);
    }
}

// abs and copysign change the sign bit alone for every class of value, each against each as the sign source, through
// memory and with the operands by-value parameters: zeros, the least and the greatest denormal, one, the greatest
// finite, infinities, signalling NaNs of the least and the greatest payload and quiet NaNs, of both signs.
TYPED_TEST(FloatOpsTest, AbsAndCopysignChangeTheSignBitAlone) {
    if (x87FloatMath()) {
        GTEST_SKIP() << "an x87 load quiets a signalling NaN";
    }
    using TVec = TypeParam;
    constexpr std::size_t n = TVec::size();
    const std::uint32_t values[] = {0x00000000u, 0x80000000u, 0x00000001u, 0x80000001u, 0x007FFFFFu, 0x807FFFFFu, 0x3F800000u,
                                    0xBF800000u, 0x7F7FFFFFu, 0xFF7FFFFFu, 0x7F800000u, 0xFF800000u, 0x7F800001u, 0xFF800001u,
                                    0x7FBFFFFFu, 0xFFBFFFFFu, 0x7FC00000u, 0xFFC00000u, 0x7FFFFFFFu, 0xFFFFFFFFu};
    constexpr std::size_t count = sizeof(values) / sizeof(values[0]);
    for (std::size_t m = 0ul; m < count; ++m) {
        for (std::size_t s = 0ul; s < count; ++s) {
            std::uint32_t x[n];
            std::uint32_t y[n];
            for (std::size_t i = 0ul; i < n; ++i) {
                x[i] = values[(m + i) % count];
                y[i] = values[(s + i) % count];
            }
            alignas(TVec::alignment()) float operands[2][n];
            std::memcpy(operands[0], x, sizeof(x));
            std::memcpy(operands[1], y, sizeof(y));
            const TVec a = TVec::fromAlignedSource(operands[0]);
            const TVec b = TVec::fromAlignedSource(operands[1]);
            float r[4][n];
            lanes::store(abs(a), r[0]);
            lanes::store(copysign(a, b), r[1]);
            lanes::store(abs(TVec{operands[0][0]}), r[2]);
            lanes::store(copysign(TVec{operands[0][0]}, TVec{operands[1][0]}), r[3]);
            std::uint32_t results[4][n];
            std::memcpy(results, r, sizeof(r));
            for (std::size_t i = 0ul; i < n; ++i) {
                ASSERT_EQ(results[0][i], x[i] & 0x7FFFFFFFu);
                ASSERT_EQ(results[1][i], (x[i] & 0x7FFFFFFFu) | (y[i] & 0x80000000u));
                ASSERT_EQ(results[2][i], x[0] & 0x7FFFFFFFu);
                ASSERT_EQ(results[3][i], (x[0] & 0x7FFFFFFFu) | (y[0] & 0x80000000u));
            }
        }
    }
}

// The AND, OR and XOR of two broadcasts hold the two values' bits in every lane, each value against each (the trap
// TRIMD_HAS_MISCOMPILED_BROADCAST_BIT_OPERATIONS names).
TYPED_TEST(FloatOpsTest, BitOperationsOfTwoBroadcastsAreTheValuesBits) {
    using TVec = TypeParam;
    constexpr std::size_t n = TVec::size();
    const std::uint32_t values[] = {0x3F800000u, 0xBF800000u, 0x00000001u, 0x80000000u, 0x7F7FFFFFu, 0x40490FDBu};
    constexpr std::size_t count = sizeof(values) / sizeof(values[0]);
    for (std::size_t m = 0ul; m < count; ++m) {
        for (std::size_t s = 0ul; s < count; ++s) {
            const std::uint32_t x = values[m];
            const std::uint32_t y = values[s];
            float operands[2];
            std::memcpy(&operands[0], &x, sizeof(x));
            std::memcpy(&operands[1], &y, sizeof(y));
            const TVec a{operands[0]};
            const TVec b{operands[1]};
            float r[3][n];
            lanes::store(a & b, r[0]);
            lanes::store(a | b, r[1]);
            lanes::store(a ^ b, r[2]);
            std::uint32_t results[3][n];
            std::memcpy(results, r, sizeof(r));
            for (std::size_t i = 0ul; i < n; ++i) {
                ASSERT_EQ(results[0][i], x & y);
                ASSERT_EQ(results[1][i], x | y);
                ASSERT_EQ(results[2][i], x ^ y);
            }
        }
    }
}

}  // namespace

TRIMD_IGNORE_GLOBAL_CONSTRUCTORS_POP

TRIMD_PRECISE_FP_END
