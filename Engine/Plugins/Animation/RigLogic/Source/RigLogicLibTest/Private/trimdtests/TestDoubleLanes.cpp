// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// The references round as written, so the TU is one Precise region.
#include "trimdtests/FPRegions.h"

#include "trimd/FPModel.h"

TRIMD_PRECISE_FP_BEGIN

#include "trimdtests/LaneValues.h"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <type_traits>
#include <vector>

TRIMD_IGNORE_GLOBAL_CONSTRUCTORS_PUSH

namespace {

template<typename TVec>
class DoubleLanesTest : public ::testing::Test {};

TYPED_TEST_SUITE(DoubleLanesTest, lanes::DoubleTypes, );

std::uint64_t bits(double value) {
    return trimd::bitcast<std::uint64_t>(value);
}

double mask(bool value) {
    return trimd::bitcast<double>(value ? ~std::uint64_t{0} : std::uint64_t{0});
}

// A value through memory the compiler may not see through. Clang merges a sin and a cos of one operand that it sees in
// one block into one sincos call, whose result Apple's libm gives a last bit away from cos's for some values. impl::apply
// keeps the vectors' own loops apart, but a two-element loop is flattened whatever its loop pragma says, so the sin and
// the cos below, and the references, each read their own copy of the operands.
double opaque(double value) {
    volatile double stored = value;
    return stored;
}

// Every element-wise operation is the scalar double one, to the bit, on every backend and width.
TYPED_TEST(DoubleLanesTest, EveryElementIsTheScalarResult) {
    if (x87FloatMath()) {
        GTEST_SKIP() << "x87 float math does not give the scalar reference's bits";
    }
    using TVec = TypeParam;
    constexpr std::size_t n = TVec::size();
    const std::vector<double> values = lanes::values<double>(97ul, 0xD0D0u);
    for (std::size_t first = 0ul; first < values.size(); ++first) {
        const TVec a = lanes::load<TVec>(values, first);
        const TVec b = lanes::load<TVec>(values, first * 7ul + 3ul);
        const TVec c = lanes::load<TVec>(values, first * 11ul + 5ul);
        double r[22][n];
        lanes::store(a + b, r[0]);
        lanes::store(a - b, r[1]);
        lanes::store(a * b, r[2]);
        lanes::store(a / b, r[3]);
        lanes::store(sqrt(a), r[4]);
        lanes::store(abs(a), r[5]);
        lanes::store(-a, r[6]);
        lanes::store(min(a, b), r[7]);
        lanes::store(max(a, b), r[8]);
        lanes::store(copysign(a, b), r[9]);
        lanes::store(select(a < b, a, c), r[10]);
        lanes::store(a == b, r[11]);
        lanes::store(a != b, r[12]);
        lanes::store(a < b, r[13]);
        lanes::store(a <= b, r[14]);
        lanes::store(a > b, r[15]);
        lanes::store(a >= b, r[16]);
        lanes::store(a & b, r[17]);
        lanes::store(a | b, r[18]);
        lanes::store(a ^ b, r[19]);
        lanes::store(~a, r[20]);
        lanes::store(andnot(a, b), r[21]);
        std::uint32_t signs = 0u;
        std::uint32_t less = 0u;
        std::uint32_t compared[6] = {};
        for (std::size_t i = 0ul; i < n; ++i) {
            const double x = values[(first + i) % values.size()];
            const double y = values[(first * 7ul + 3ul + i) % values.size()];
            const double z = values[(first * 11ul + 5ul + i) % values.size()];
            ASSERT_TRUE(lanes::sameValue(r[0][i], x + y)) << x << " + " << y;
            ASSERT_TRUE(lanes::sameValue(r[1][i], x - y)) << x << " - " << y;
            ASSERT_TRUE(lanes::sameValue(r[2][i], x * y)) << x << " * " << y;
            ASSERT_TRUE(lanes::sameValue(r[3][i], x / y)) << x << " / " << y;
            ASSERT_TRUE(lanes::sameValue(r[4][i], std::sqrt(x))) << "sqrt " << x;
            ASSERT_EQ(bits(r[5][i]), bits(x) & 0x7FFFFFFFFFFFFFFFull) << "abs " << x;
            ASSERT_EQ(bits(r[6][i]), bits(x) ^ 0x8000000000000000ull) << "negate " << x;
            ASSERT_TRUE(lanes::sameBits(r[7][i], x < y ? x : y)) << "min " << x << ", " << y;
            ASSERT_TRUE(lanes::sameBits(r[8][i], x > y ? x : y)) << "max " << x << ", " << y;
            ASSERT_EQ(bits(r[9][i]), (bits(x) & 0x7FFFFFFFFFFFFFFFull) | (bits(y) & 0x8000000000000000ull));
            ASSERT_TRUE(lanes::sameBits(r[10][i], x < y ? x : z));
            ASSERT_TRUE(lanes::sameBits(r[11][i], mask(x == y)));
            ASSERT_TRUE(lanes::sameBits(r[12][i], mask(x != y)));
            ASSERT_TRUE(lanes::sameBits(r[13][i], mask(x < y)));
            ASSERT_TRUE(lanes::sameBits(r[14][i], mask(x <= y)));
            ASSERT_TRUE(lanes::sameBits(r[15][i], mask(x > y)));
            ASSERT_TRUE(lanes::sameBits(r[16][i], mask(x >= y)));
            ASSERT_EQ(bits(r[17][i]), bits(x) & bits(y));
            ASSERT_EQ(bits(r[18][i]), bits(x) | bits(y));
            ASSERT_EQ(bits(r[19][i]), bits(x) ^ bits(y));
            ASSERT_EQ(bits(r[20][i]), ~bits(x));
            ASSERT_EQ(bits(r[21][i]), ~bits(x) & bits(y));
            signs |= static_cast<std::uint32_t>(bits(x) >> 63u) << i;
            less |= static_cast<std::uint32_t>(x < y) << i;
            compared[0] |= static_cast<std::uint32_t>(x == y) << i;
            compared[1] |= static_cast<std::uint32_t>(x != y) << i;
            compared[2] |= static_cast<std::uint32_t>(x < y) << i;
            compared[3] |= static_cast<std::uint32_t>(x <= y) << i;
            compared[4] |= static_cast<std::uint32_t>(x > y) << i;
            compared[5] |= static_cast<std::uint32_t>(x >= y) << i;
        }
        const TVec comparisons[6] = {(a == b), (a != b), (a < b), (a <= b), (a > b), (a >= b)};
        for (std::size_t k = 0ul; k < 6ul; ++k) {
            const trimd::Mask<n> comparisonMask = trimd::convert<trimd::Mask<n>>(comparisons[k]);
            ASSERT_EQ(comparisonMask.data, compared[k]) << "comparison " << k;
            ASSERT_EQ(comparisonMask.data >> n, 0u) << "comparison " << k;
        }
        const trimd::Mask<n> lessMask = trimd::convert<trimd::Mask<n>>(a < b);
        ASSERT_EQ(trimd::convert<trimd::Mask<n>>(a).data, signs);
        ASSERT_EQ(lessMask.data, less);
        ASSERT_EQ(lessMask.any(), less != 0u);
        ASSERT_EQ(lessMask.all(), less == (1u << n) - 1u);
        double lanesOfMask[n];
        lanes::store(trimd::convert<TVec>(lessMask), lanesOfMask);
        for (std::size_t i = 0ul; i < n; ++i) {
            const bool set = ((less >> i) & 1u) != 0u;
            ASSERT_EQ(lessMask.test(i), set);
            ASSERT_EQ(bits(lanesOfMask[i]), set ? ~std::uint64_t{0} : std::uint64_t{0});
        }
    }
}

// The operations defined on the bits keep a signalling NaN, as an operand and as a result: each operand pair below
// makes one out of |, &, ^, ~ or andnot. The lanes travel as bits, since a double that a 32-bit x86 call returns by
// value comes back quiet. Five passes rotate the five pairs through every lane.
TYPED_TEST(DoubleLanesTest, BitOperationsKeepASignallingNaN) {
    if (x87FloatMath()) {
        GTEST_SKIP() << "an x87 load quiets a signalling NaN";
    }
    using TVec = TypeParam;
    constexpr std::size_t n = TVec::size();
    const std::uint64_t left[5] = {0x7FF0000000000000ull,
                                   0x7FF4000000000123ull,
                                   0x0008000000000000ull,
                                   0xFFF0000000000001ull,
                                   0x7FF4000000000001ull};
    const std::uint64_t right[5] = {0x0000000000000001ull,
                                    0x7FF0000000000103ull,
                                    0x7FF8000000000001ull,
                                    0x7FF0000000000003ull,
                                    0x8000000000000000ull};
    for (std::size_t shift = 0ul; shift < 5ul; ++shift) {
        std::uint64_t x[n];
        std::uint64_t y[n];
        std::uint64_t ones[n];
        std::uint64_t lane = {};
        for (std::size_t i = 0ul; i < n; ++i) {
            // The lane index in the low mantissa bits makes every lane's operand its own; the sign sources stay as
            // written, negative zero among them.
            x[i] = left[(i + shift) % 5u] ^ (lane << 4u);
            y[i] = right[(i + shift) % 5u];
            ++lane;
            ones[i] = ~std::uint64_t{0};
        }
        alignas(TVec::alignment()) double operands[3][n];
        std::memcpy(operands[0], x, sizeof(x));
        std::memcpy(operands[1], y, sizeof(y));
        std::memcpy(operands[2], ones, sizeof(ones));
        const TVec a = TVec::fromAlignedSource(operands[0]);
        const TVec b = TVec::fromAlignedSource(operands[1]);
        const TVec all = TVec::fromAlignedSource(operands[2]);
        double r[13][n];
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
        std::uint64_t results[13][n];
        std::memcpy(results, r, sizeof(r));
        for (std::size_t i = 0ul; i < n; ++i) {
            EXPECT_EQ(results[0][i], x[i] | y[i]);
            EXPECT_EQ(results[1][i], x[i] & y[i]);
            EXPECT_EQ(results[2][i], x[i] ^ y[i]);
            EXPECT_EQ(results[3][i], ~x[i]);
            EXPECT_EQ(results[4][i], ~x[i] & y[i]);
            EXPECT_EQ(results[5][i], x[i] ^ 0x8000000000000000ull);
            EXPECT_EQ(results[6][i], x[i]);
            EXPECT_EQ(results[7][i], y[i]);
            EXPECT_EQ(results[8][i], x[i]);
            EXPECT_EQ(results[9][i], x[0]);
            EXPECT_EQ(results[10][i], x[i] & 0x7FFFFFFFFFFFFFFFull);
            EXPECT_EQ(results[11][i], (x[i] & 0x7FFFFFFFFFFFFFFFull) | (y[i] & 0x8000000000000000ull));
            EXPECT_EQ(results[12][i], (y[i] & 0x7FFFFFFFFFFFFFFFull) | (x[i] & 0x8000000000000000ull));
            EXPECT_EQ(trimd::bitcast<std::uint64_t>(trimd::bitcast<double>(x[i])), x[i]);
        }
    }
}

// abs and copysign change the sign bit alone for every class of value, each against each as the sign source, through
// memory and with the operands by-value parameters: zeros, the least and the greatest denormal, one, the greatest
// finite, infinities, signalling NaNs of the least and the greatest payload and quiet NaNs, of both signs.
TYPED_TEST(DoubleLanesTest, AbsAndCopysignChangeTheSignBitAlone) {
    if (x87FloatMath()) {
        GTEST_SKIP() << "an x87 load quiets a signalling NaN";
    }
    using TVec = TypeParam;
    constexpr std::size_t n = TVec::size();
    const std::uint64_t values[] = {0x0000000000000000ull, 0x8000000000000000ull, 0x0000000000000001ull, 0x8000000000000001ull,
                                    0x000FFFFFFFFFFFFFull, 0x800FFFFFFFFFFFFFull, 0x3FF0000000000000ull, 0xBFF0000000000000ull,
                                    0x7FEFFFFFFFFFFFFFull, 0xFFEFFFFFFFFFFFFFull, 0x7FF0000000000000ull, 0xFFF0000000000000ull,
                                    0x7FF0000000000001ull, 0xFFF0000000000001ull, 0x7FF7FFFFFFFFFFFFull, 0xFFF7FFFFFFFFFFFFull,
                                    0x7FF8000000000000ull, 0xFFF8000000000000ull, 0x7FFFFFFFFFFFFFFFull, 0xFFFFFFFFFFFFFFFFull};
    constexpr std::size_t count = sizeof(values) / sizeof(values[0]);
    constexpr std::uint64_t magnitude = 0x7FFFFFFFFFFFFFFFull;
    for (std::size_t m = 0ul; m < count; ++m) {
        for (std::size_t s = 0ul; s < count; ++s) {
            std::uint64_t x[n];
            std::uint64_t y[n];
            for (std::size_t i = 0ul; i < n; ++i) {
                x[i] = values[(m + i) % count];
                y[i] = values[(s + i) % count];
            }
            alignas(TVec::alignment()) double operands[2][n];
            std::memcpy(operands[0], x, sizeof(x));
            std::memcpy(operands[1], y, sizeof(y));
            const TVec a = TVec::fromAlignedSource(operands[0]);
            const TVec b = TVec::fromAlignedSource(operands[1]);
            double r[4][n];
            lanes::store(abs(a), r[0]);
            lanes::store(copysign(a, b), r[1]);
            lanes::store(abs(TVec{operands[0][0]}), r[2]);
            lanes::store(copysign(TVec{operands[0][0]}, TVec{operands[1][0]}), r[3]);
            std::uint64_t results[4][n];
            std::memcpy(results, r, sizeof(r));
            for (std::size_t i = 0ul; i < n; ++i) {
                ASSERT_EQ(results[0][i], x[i] & magnitude);
                ASSERT_EQ(results[1][i], (x[i] & magnitude) | (y[i] & ~magnitude));
                ASSERT_EQ(results[2][i], x[0] & magnitude);
                ASSERT_EQ(results[3][i], (x[0] & magnitude) | (y[0] & ~magnitude));
            }
        }
    }
}

TYPED_TEST(DoubleLanesTest, LibmPerElement) {
    using TVec = TypeParam;
    constexpr std::size_t n = TVec::size();
    std::vector<double> values;
    std::vector<double> copies;
    for (int i = -40; i < 40; ++i) {
        values.push_back(0.0731 * i);
        copies.push_back(opaque(values.back()));
    }
    for (std::size_t first = 0ul; first < values.size(); ++first) {
        const TVec a = lanes::load<TVec>(values, first);
        const TVec b = lanes::load<TVec>(values, first * 3ul + 1ul);
        double r[5][n];
        lanes::store(sin(a), r[0]);
        lanes::store(cos(lanes::load<TVec>(copies, first)), r[1]);
        lanes::store(asin(a * TVec{0.3}), r[2]);
        lanes::store(acos(a * TVec{0.3}), r[3]);
        lanes::store(atan2(a, b), r[4]);
        for (std::size_t i = 0ul; i < n; ++i) {
            const double x = values[(first + i) % values.size()];
            const double y = values[(first * 3ul + 1ul + i) % values.size()];
            ASSERT_TRUE(lanes::sameValue(r[0][i], std::sin(opaque(x)))) << "sin " << x;
            ASSERT_TRUE(lanes::sameValue(r[1][i], std::cos(opaque(x)))) << "cos " << x;
            ASSERT_TRUE(lanes::sameValue(r[2][i], std::asin(x * 0.3))) << "asin " << x * 0.3;
            ASSERT_TRUE(lanes::sameValue(r[3][i], std::acos(x * 0.3))) << "acos " << x * 0.3;
            ASSERT_TRUE(lanes::sameValue(r[4][i], std::atan2(x, y))) << "atan2 " << x << ", " << y;
        }
    }
}

// rcp and rsqrt: exact on the scalar tier, SSE and AVX, an estimate on AVX-512 and AArch64; on every backend within
// 2^-11 relative for |x| in [2^-1021, 2^1021] (rsqrt for a positive x), the IEEE answer for the zeros, the infinities
// and NaN, NaN for rsqrt of a negative, and the input's sign where an rcp estimate flushes to an infinity or a zero.
TYPED_TEST(DoubleLanesTest, RcpAndRsqrtAreWithinTheEstimateBound) {
    using TVec = TypeParam;
    constexpr std::size_t n = TVec::size();
    const std::vector<double> values = lanes::values<double>(257ul, 0x2718u);
    const double tolerance = std::ldexp(1.0, -11);
    for (std::size_t first = 0ul; first < values.size(); first += n) {
        double reciprocals[n];
        double roots[n];
        lanes::store(rcp(lanes::load<TVec>(values, first)), reciprocals);
        lanes::store(rsqrt(lanes::load<TVec>(values, first)), roots);
        for (std::size_t i = 0ul; i < n; ++i) {
            const double x = values[(first + i) % values.size()];
            const double r = reciprocals[i];
            const double s = roots[i];
            const bool negative = std::signbit(x);
            if (std::isnan(x)) {
                ASSERT_TRUE(std::isnan(r) && std::isnan(s)) << "rcp, rsqrt of NaN";
            } else if (x == 0.0) {
                ASSERT_TRUE(std::isinf(r) && std::signbit(r) == negative) << "rcp(" << x << ") = " << r;
                ASSERT_TRUE(std::isinf(s) && std::signbit(s) == negative) << "rsqrt(" << x << ") = " << s;
            } else if (std::isinf(x)) {
                ASSERT_TRUE(r == 0.0 && std::signbit(r) == negative) << "rcp(" << x << ") = " << r;
                ASSERT_TRUE(negative ? std::isnan(s) : (s == 0.0 && !std::signbit(s))) << "rsqrt(" << x << ") = " << s;
            } else if (std::fabs(x) >= std::ldexp(1.0, -1021) && std::fabs(x) <= std::ldexp(1.0, 1021)) {
                const double exact = 1.0 / x;
                ASSERT_LE(std::fabs(r - exact), tolerance * std::fabs(exact)) << "rcp(" << x << ")";
                if (negative) {
                    ASSERT_TRUE(std::isnan(s)) << "rsqrt(" << x << ") = " << s;
                } else {
                    const double exactRoot = 1.0 / std::sqrt(x);
                    ASSERT_LE(std::fabs(s - exactRoot), tolerance * exactRoot) << "rsqrt(" << x << ")";
                }
            } else {
                ASSERT_EQ(std::signbit(r), negative) << "rcp(" << x << ") = " << r;
                ASSERT_TRUE(negative ? std::isnan(s) : s >= 0.0) << "rsqrt(" << x << ") = " << s;
            }
        }
    }
}

// The constructors, the loads and stores, the float widening and narrowing.
TYPED_TEST(DoubleLanesTest, LoadsStoresAndFloatConversions) {
    using TVec = TypeParam;
    constexpr std::size_t n = TVec::size();
    alignas(TVec::alignment()) double source[n];
    // 2 * n elements, as every array here that takes a vector one element past its aligned start (TestMeta.cpp's
    // sameMaskedStores has the reason).
    alignas(TVec::alignment()) float floats[2 * n];
    for (std::size_t i = 0ul; i < n; ++i) {
        source[i] = 1.0 / 3.0 + static_cast<double>(i);
        floats[i + 1] = 0.1f * static_cast<float>(i + 1);
    }
    double out[n];
    lanes::store(TVec{}, out);
    for (std::size_t i = 0ul; i < n; ++i) {
        ASSERT_EQ(bits(out[i]), 0u);
    }
    lanes::store(TVec{-2.5}, out);
    for (std::size_t i = 0ul; i < n; ++i) {
        ASSERT_EQ(out[i], -2.5);
    }
    lanes::store(TVec::loadSingleValue(source), out);
    for (std::size_t i = 0ul; i < n; ++i) {
        ASSERT_EQ(out[i], (i == 0ul) ? source[0] : 0.0);
    }
    TVec loaded;
    loaded.alignedLoad(source);
    alignas(TVec::alignment()) double unaligned[2 * n];
    loaded.unalignedStore(unaligned + 1);
    lanes::store(TVec::fromUnalignedSource(unaligned + 1), out);
    for (std::size_t i = 0ul; i < n; ++i) {
        ASSERT_EQ(out[i], source[i]);
    }
    // One element past an aligned start is misaligned for every vector: the float overloads of fromUnalignedSource and
    // unalignedStore take any float address.
    lanes::store(TVec::fromUnalignedSource(floats + 1), out);
    for (std::size_t i = 0ul; i < n; ++i) {
        ASSERT_EQ(out[i], static_cast<double>(floats[i + 1]));
    }
    alignas(TVec::alignment()) float narrowed[2 * n];
    TVec::fromAlignedSource(source).unalignedStore(narrowed + 1);
    for (std::size_t i = 0ul; i < n; ++i) {
        ASSERT_TRUE(lanes::sameBits(narrowed[i + 1], static_cast<float>(source[i])));
    }
    // Beyond the float range the store gives the infinity of the lane's sign on every backend (the IEEE conversion, as
    // cvtpd2ps and fcvtn round), and a value below the halfway point past FLT_MAX rounds down to FLT_MAX. Four passes
    // rotate the four values, so every lane of every width converts each of them (a two-lane vector included).
    const double most = static_cast<double>(std::numeric_limits<float>::max());
    const double wide[4] = {1e100, -std::numeric_limits<double>::max(), most + std::ldexp(1.0, 102), std::ldexp(-1.0, 128)};
    const float inf = std::numeric_limits<float>::infinity();
    const float expected[4] = {inf, -inf, std::numeric_limits<float>::max(), -inf};
    alignas(TVec::alignment()) double beyond[n];
    for (std::size_t shift = 0ul; shift < 4ul; ++shift) {
        for (std::size_t i = 0ul; i < n; ++i) {
            beyond[i] = wide[(i + shift) % 4u];
        }
        TVec::fromAlignedSource(beyond).unalignedStore(narrowed + 1);
        for (std::size_t i = 0ul; i < n; ++i) {
            ASSERT_TRUE(lanes::sameBits(narrowed[i + 1], expected[(i + shift) % 4u])) << "lane " << i << ", shift " << shift;
        }
    }
}

// The N-value constructors put the values in element order. The composites' four- and eight-value forms exist only where
// the halves have two and four lanes.
static_assert(std::is_constructible<trimd::scalar::D256, double, double, double, double>::value, "");
static_assert(!std::is_constructible<trimd::scalar::F256, float, float, float, float>::value, "");
static_assert(std::is_constructible<trimd::scalar::D512, double, double, double, double, double, double, double, double>::value,
              "");
static_assert(
    !std::is_constructible<trimd::fallback::T512<trimd::scalar::F256>, float, float, float, float, float, float, float, float>::
        value,
    "");

template<typename TVec>
TVec counting(std::integral_constant<std::size_t, 2>) {
    return TVec{1.0, 2.0};
}

template<typename TVec>
TVec counting(std::integral_constant<std::size_t, 4>) {
    return TVec{1.0, 2.0, 3.0, 4.0};
}

template<typename TVec>
TVec counting(std::integral_constant<std::size_t, 8>) {
    return TVec{1.0, 2.0, 3.0, 4.0, 5.0, 6.0, 7.0, 8.0};
}

TYPED_TEST(DoubleLanesTest, ValueConstructorsAreInElementOrder) {
    using TVec = TypeParam;
    double out[TVec::size()];
    lanes::store(counting<TVec>(std::integral_constant<std::size_t, TVec::size()>{}), out);
    for (std::size_t i = 0ul; i < TVec::size(); ++i) {
        ASSERT_EQ(out[i], static_cast<double>(i + 1ul));
    }
}

// sum() adds in one fixed tree per width, (d0 + d1) + (d2 + d3) and so on, on every backend. The operands are chosen so
// that the tree shows in the bits: over the first four values every other reduction tree (all 15) gives a different
// result, and over the eight every other pairwise tree (314) and every one-at-a-time order (20160) does, enumerated
// offline in IEEE double arithmetic. The left-to-right order, a plain loop's, is checked here as well.
TYPED_TEST(DoubleLanesTest, SumIsTheFixedTree) {
    if (x87FloatMath()) {
        GTEST_SKIP() << "x87 float math does not give the scalar reference's bits";
    }
    using TVec = TypeParam;
    constexpr std::size_t n = TVec::size();
    const std::vector<double> values{1e16, -1e15, 0.5, 1e-8, 1e8, -2.0, -1e16, 7.0};
    std::vector<double> level(values.begin(), values.begin() + static_cast<std::ptrdiff_t>(n));
    double leftToRight = level[0];
    for (std::size_t i = 1ul; i < n; ++i) {
        leftToRight += level[i];
    }
    while (level.size() > 1ul) {
        std::vector<double> sums;
        for (std::size_t i = 0ul; i < level.size(); i += 2ul) {
            sums.push_back(level[i] + level[i + 1ul]);
        }
        level.swap(sums);
    }
    const double expected = level[0];
    ASSERT_TRUE(n == 2ul || !lanes::sameBits(leftToRight, expected));
    ASSERT_TRUE(lanes::sameBits(lanes::load<TVec>(values, 0ul).sum(), expected));
}

// The AND, OR and XOR of two broadcasts hold the two values' bits in every lane, each value against each, and the
// negation of a broadcast the value's with the sign bit flipped.
TYPED_TEST(DoubleLanesTest, BitOperationsOfTwoBroadcastsAreTheValuesBits) {
    using TVec = TypeParam;
    constexpr std::size_t n = TVec::size();
    const std::uint64_t values[] = {0x3FF0000000000000ull,
                                    0xBFF0000000000000ull,
                                    0x0000000000000001ull,
                                    0x8000000000000000ull,
                                    0x7FEFFFFFFFFFFFFFull,
                                    0x400921FB54442D18ull};
    constexpr std::size_t count = sizeof(values) / sizeof(values[0]);
    for (std::size_t m = 0ul; m < count; ++m) {
        for (std::size_t s = 0ul; s < count; ++s) {
            const std::uint64_t x = values[m];
            const std::uint64_t y = values[s];
            double operands[2];
            std::memcpy(&operands[0], &x, sizeof(x));
            std::memcpy(&operands[1], &y, sizeof(y));
            const TVec a{operands[0]};
            const TVec b{operands[1]};
            double r[4][n];
            lanes::store(a & b, r[0]);
            lanes::store(a | b, r[1]);
            lanes::store(a ^ b, r[2]);
            lanes::store(-a, r[3]);
            std::uint64_t results[4][n];
            std::memcpy(results, r, sizeof(r));
            for (std::size_t i = 0ul; i < n; ++i) {
                ASSERT_EQ(results[0][i], x & y);
                ASSERT_EQ(results[1][i], x | y);
                ASSERT_EQ(results[2][i], x ^ y);
                ASSERT_EQ(results[3][i], x ^ 0x8000000000000000ull);
            }
        }
    }
}

}  // namespace

TRIMD_IGNORE_GLOBAL_CONSTRUCTORS_POP

TRIMD_PRECISE_FP_END
