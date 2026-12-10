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
#include <utility>
#include <vector>

TRIMD_IGNORE_GLOBAL_CONSTRUCTORS_PUSH

namespace {

std::int32_t wrap(std::int64_t value) {
    return trimd::bitcast<std::int32_t>(static_cast<std::uint32_t>(static_cast<std::uint64_t>(value)));
}

std::int32_t mask(bool value) {
    return value ? -1 : 0;
}

template<typename TVec>
class IntegerLanesTest : public ::testing::Test {};

TYPED_TEST_SUITE(IntegerLanesTest, lanes::IntegerTypes, );

// Whether `NAME(args)` is callable on a vector type (the overload-based detection TestLaneOf uses for value()).
#define TRIMD_TEST_DETECT(NAME, ...)                                                                                             \
    template<typename TVec>                                                                                                      \
    struct Has_##NAME {                                                                                                          \
        template<typename T>                                                                                                     \
        static std::true_type test(decltype(NAME(__VA_ARGS__))*);                                                                \
        template<typename>                                                                                                       \
        static std::false_type test(...);                                                                                        \
        static constexpr bool value = decltype(test<TVec>(nullptr))::value;                                                      \
    };
TRIMD_TEST_DETECT(fma, std::declval<const T&>(), std::declval<const T&>(), std::declval<const T&>())
TRIMD_TEST_DETECT(sqrt, std::declval<const T&>())
TRIMD_TEST_DETECT(rsqrt, std::declval<const T&>())
TRIMD_TEST_DETECT(copysign, std::declval<const T&>(), std::declval<const T&>())
TRIMD_TEST_DETECT(rcp, std::declval<const T&>())
TRIMD_TEST_DETECT(sin, std::declval<const T&>())
TRIMD_TEST_DETECT(cos, std::declval<const T&>())
TRIMD_TEST_DETECT(asin, std::declval<const T&>())
TRIMD_TEST_DETECT(acos, std::declval<const T&>())
TRIMD_TEST_DETECT(atan2, std::declval<const T&>(), std::declval<const T&>())
#undef TRIMD_TEST_DETECT

// The float element's functions are not the integer vectors': fma, sqrt, rsqrt, copysign, rcp and the libm functions
// are callable on no integer vector of the build, scalar or SIMD, nor on the one-lane T32<std::int32_t>, and all of
// them are callable on the float vector. One assertion per function, so a failing compiler names the function.
#define TRIMD_TEST_NOT_ON_INTEGER(NAME)                                                                                          \
    static_assert(!Has_##NAME<TVec>::value, #NAME " is callable on an integer vector");                                          \
    static_assert(!Has_##NAME<trimd::scalar::T32<std::int32_t>>::value, #NAME " is callable on the one-lane integer form");      \
    static_assert(Has_##NAME<trimd::F128>::value, #NAME " is not callable on the float vector")
TYPED_TEST(IntegerLanesTest, HasNoFloatFunctions) {
    using TVec = TypeParam;
    // VS2015's <cmath> (xtgmath.h, lines 143-151) declares a three-argument fma(T1, T2, T3) template with no constraint
    // on its arguments, where its two-argument functions have is_arithmetic; _Common_float_type of a class type is
    // float, so fma(i, i, i) on an integer vector names that template (the call would fail in its body) and the
    // detection reads "callable" from it, not from TRiMD. VS2017 onwards constrain it (14.16, 14.29, 14.44 and 14.51
    // pass), so the two integer assertions for fma are skipped on VS2015 alone.
#if !(defined(_MSC_VER) && _MSC_VER < 1910)
    static_assert(!Has_fma<TVec>::value, "fma is callable on an integer vector");
    static_assert(!Has_fma<trimd::scalar::T32<std::int32_t>>::value, "fma is callable on the one-lane integer form");
#endif  // !(VS2015)
    static_assert(Has_fma<trimd::F128>::value, "fma is not callable on the float vector");
    TRIMD_TEST_NOT_ON_INTEGER(sqrt);
    TRIMD_TEST_NOT_ON_INTEGER(rsqrt);
    TRIMD_TEST_NOT_ON_INTEGER(copysign);
    TRIMD_TEST_NOT_ON_INTEGER(rcp);
    TRIMD_TEST_NOT_ON_INTEGER(sin);
    TRIMD_TEST_NOT_ON_INTEGER(cos);
    TRIMD_TEST_NOT_ON_INTEGER(asin);
    TRIMD_TEST_NOT_ON_INTEGER(acos);
    TRIMD_TEST_NOT_ON_INTEGER(atan2);
    SUCCEED();
}
#undef TRIMD_TEST_NOT_ON_INTEGER

// Every operation is the scalar two's complement one, element by element, on every backend and width.
TYPED_TEST(IntegerLanesTest, EveryElementIsTheScalarResult) {
    using TVec = TypeParam;
    constexpr std::size_t n = TVec::size();
    const std::vector<std::int32_t> values = lanes::integers(61ul, 0xA5A5u);
    for (std::size_t first = 0ul; first < values.size(); ++first) {
        const TVec a = lanes::load<TVec>(values, first);
        const TVec b = lanes::load<TVec>(values, first * 7ul + 3ul);
        std::int32_t r[16][n];
        lanes::store(a + b, r[0]);
        lanes::store(a - b, r[1]);
        lanes::store(a & b, r[2]);
        lanes::store(a | b, r[3]);
        lanes::store(a ^ b, r[4]);
        lanes::store(~a, r[5]);
        lanes::store(-a, r[6]);
        lanes::store(andnot(a, b), r[7]);
        lanes::store(a == b, r[8]);
        lanes::store(a != b, r[9]);
        lanes::store(a < b, r[10]);
        lanes::store(a <= b, r[11]);
        lanes::store(a > b, r[12]);
        lanes::store(a >= b, r[13]);
        lanes::store(a == a, r[14]);
        TVec c = a;
        c += b;
        c -= a;
        lanes::store(c, r[15]);
        for (std::size_t i = 0ul; i < n; ++i) {
            const std::int32_t x = values[(first + i) % values.size()];
            const std::int32_t y = values[(first * 7ul + 3ul + i) % values.size()];
            ASSERT_EQ(r[0][i], wrap(static_cast<std::int64_t>(x) + y));
            ASSERT_EQ(r[1][i], wrap(static_cast<std::int64_t>(x) - y));
            ASSERT_EQ(r[2][i], x & y);
            ASSERT_EQ(r[3][i], x | y);
            ASSERT_EQ(r[4][i], x ^ y);
            ASSERT_EQ(r[5][i], ~x);
            ASSERT_EQ(r[6][i], wrap(-static_cast<std::int64_t>(x)));
            ASSERT_EQ(r[7][i], ~x & y);
            ASSERT_EQ(r[8][i], mask(x == y));
            ASSERT_EQ(r[9][i], mask(x != y));
            ASSERT_EQ(r[10][i], mask(x < y));
            ASSERT_EQ(r[11][i], mask(x <= y));
            ASSERT_EQ(r[12][i], mask(x > y));
            ASSERT_EQ(r[13][i], mask(x >= y));
            ASSERT_EQ(r[14][i], -1);
            ASSERT_EQ(r[15][i], y);
        }
    }
}

TYPED_TEST(IntegerLanesTest, ConstructorsAndLoads) {
    using TVec = TypeParam;
    constexpr std::size_t n = TVec::size();
    alignas(TVec::alignment()) std::int32_t source[n];
    for (std::size_t i = 0ul; i < n; ++i) {
        source[i] = static_cast<std::int32_t>(i * 3u) - 7;
    }
    std::int32_t out[n];
    lanes::store(TVec{}, out);
    for (std::size_t i = 0ul; i < n; ++i) {
        ASSERT_EQ(out[i], 0);
    }
    lanes::store(TVec{-5}, out);
    for (std::size_t i = 0ul; i < n; ++i) {
        ASSERT_EQ(out[i], -5);
    }
    lanes::store(TVec::loadSingleValue(source), out);
    for (std::size_t i = 0ul; i < n; ++i) {
        ASSERT_EQ(out[i], (i == 0ul) ? source[0] : 0);
    }
    // One element past an aligned start is misaligned for every vector: unalignedLoad and fromUnalignedSource read any
    // int32 address, unalignedStore writes to one. The arrays hold 2 * n elements (TestMeta.cpp's sameMaskedStores has
    // the reason).
    alignas(TVec::alignment()) std::int32_t shifted[2 * n];
    for (std::size_t i = 0ul; i < n; ++i) {
        shifted[i + 1] = source[i];
    }
    TVec loaded;
    loaded.unalignedLoad(shifted + 1);
    alignas(TVec::alignment()) std::int32_t unaligned[2 * n];
    loaded.unalignedStore(unaligned + 1);
    lanes::store(TVec::fromUnalignedSource(unaligned + 1), out);
    for (std::size_t i = 0ul; i < n; ++i) {
        ASSERT_EQ(out[i], source[i]);
    }
}

// sum() is the two's complement sum of the lanes on every backend and width, wrapping around as + does: over the full
// int32 range, and over the sums that overflow by construction (INT32_MAX + 1, and INT32_MAX or INT32_MIN in every lane).
TYPED_TEST(IntegerLanesTest, SumIsTheLaneSum) {
    using TVec = TypeParam;
    constexpr std::size_t n = TVec::size();
    const std::vector<std::int32_t> values = lanes::integers(61ul, 0x5EEDu);
    for (std::size_t first = 0ul; first < values.size(); ++first) {
        std::int64_t expected = 0;
        for (std::size_t i = 0ul; i < n; ++i) {
            expected += values[(first + i) % values.size()];
        }
        ASSERT_EQ(lanes::load<TVec>(values, first).sum(), wrap(expected));
    }
    std::vector<std::int32_t> carry{2147483647, 1};
    carry.resize(n, 0);
    ASSERT_EQ(lanes::load<TVec>(carry, 0ul).sum(), -2147483647 - 1);
    ASSERT_EQ(TVec{2147483647}.sum(), wrap(static_cast<std::int64_t>(n) * 2147483647));
    ASSERT_EQ(TVec{-2147483647 - 1}.sum(), wrap(static_cast<std::int64_t>(n) * (-2147483647 - 1)));
}

// The four prefetch members take a pointer to anything, on every backend and width.
TYPED_TEST(IntegerLanesTest, PrefetchMembersTakeAnyPointer) {
    using TVec = TypeParam;
    const std::int32_t ints[4] = {1, 2, 3, 4};
    const float floats[4] = {1.0f, 2.0f, 3.0f, 4.0f};
    TVec::prefetchT0(ints);
    TVec::prefetchT1(floats);
    TVec::prefetchT2(ints);
    TVec::prefetchNTA(floats);
    SUCCEED();
}

// select applies the comparisons' masks and abs, min and max are the element's, on every backend and width; abs wraps
// around as unary minus does, so abs(INT32_MIN) is INT32_MIN on every form, the one-lane I32 included.
TYPED_TEST(IntegerLanesTest, SelectAbsMinMaxAreTheScalarResult) {
    using TVec = TypeParam;
    constexpr std::size_t n = TVec::size();
    const std::vector<std::int32_t> values = lanes::integers(61ul, 0xBEEFu);
    ASSERT_EQ(abs(trimd::I32{-2147483647 - 1}).value(), -2147483647 - 1);
    for (std::size_t first = 0ul; first < values.size(); ++first) {
        const TVec a = lanes::load<TVec>(values, first);
        const TVec b = lanes::load<TVec>(values, first * 5ul + 2ul);
        std::int32_t r[5][n];
        lanes::store(select(a < b, a, b), r[0]);
        lanes::store(select(a == a, b, a), r[1]);
        lanes::store(abs(a), r[2]);
        lanes::store(min(a, b), r[3]);
        lanes::store(max(a, b), r[4]);
        for (std::size_t i = 0ul; i < n; ++i) {
            const std::int32_t x = values[(first + i) % values.size()];
            const std::int32_t y = values[(first * 5ul + 2ul + i) % values.size()];
            ASSERT_EQ(r[0][i], (x < y) ? x : y);
            ASSERT_EQ(r[1][i], y);
            ASSERT_EQ(r[2][i], wrap((x < 0) ? -static_cast<std::int64_t>(x) : x));
            ASSERT_EQ(r[3][i], (x < y) ? x : y);
            ASSERT_EQ(r[4][i], (x > y) ? x : y);
        }
    }
}

// transpose is the 4 x 4 one on the four-lane vectors and the 8 x 8 one on the eight-lane vectors; no 512-bit vector,
// float or integer, has one. The lane count selects the overload by tag (MSVC takes two function templates that differ
// only in an enable_if on TVec::size() for one definition, C2995, and a constant `if` on it for its C4127).
template<typename TVec>
void transposeRows(TVec* rows, std::integral_constant<std::size_t, 4u> /*lanes*/) {
    transpose(rows[0], rows[1], rows[2], rows[3]);
}

template<typename TVec>
void transposeRows(TVec* rows, std::integral_constant<std::size_t, 8u> /*lanes*/) {
    transpose(rows[0], rows[1], rows[2], rows[3], rows[4], rows[5], rows[6], rows[7]);
}

template<typename TVec>
void transposeRows(TVec* /*rows*/, std::integral_constant<std::size_t, 16u> /*lanes*/) {
}

// Where row k, lane i lands: lane k of row i after a transpose, where it was on the 16-lane vectors that have none.
template<std::size_t N>
std::size_t transposedIndex(std::size_t k, std::size_t i, std::integral_constant<std::size_t, N> /*lanes*/) {
    return i * N + k;
}

std::size_t transposedIndex(std::size_t k, std::size_t i, std::integral_constant<std::size_t, 16u> /*lanes*/) {
    return k * 16u + i;
}

TYPED_TEST(IntegerLanesTest, TransposeIsTheMatrixTranspose) {
    using TVec = TypeParam;
    using Lanes = std::integral_constant<std::size_t, TVec::size()>;
    constexpr std::size_t n = TVec::size();
    TVec rows[n];
    for (std::size_t k = 0ul; k < n; ++k) {
        std::vector<std::int32_t> row(n);
        for (std::size_t i = 0ul; i < n; ++i) {
            row[i] = static_cast<std::int32_t>(k * n + i) - 7;
        }
        rows[k] = lanes::load<TVec>(row, 0ul);
    }
    transposeRows(rows, Lanes{});
    for (std::size_t k = 0ul; k < n; ++k) {
        std::int32_t out[n];
        lanes::store(rows[k], out);
        for (std::size_t i = 0ul; i < n; ++i) {
            ASSERT_EQ(out[i], static_cast<std::int32_t>(transposedIndex(k, i, Lanes{})) - 7);
        }
    }
}

// convert<Mask<N>> reads every lane's sign bit, of any value; the Mask's any, all and test agree with it on the
// comparisons' lanes, and convert back gives the all-ones lane where the bit is set and the zero lane where it is clear,
// as the float vectors' conversions do.
TYPED_TEST(IntegerLanesTest, MaskIsTheSignBitsBothWays) {
    using TVec = TypeParam;
    using TMask = trimd::Mask<TVec::size()>;
    const std::vector<std::int32_t> values = lanes::integers(61ul, 0x1619u);
    const std::uint32_t full = (1u << TVec::size()) - 1u;
    for (std::size_t first = 0ul; first < values.size(); ++first) {
        const TVec a = lanes::load<TVec>(values, first);
        const TVec b = lanes::load<TVec>(values, first * 3ul + 1ul);
        std::uint32_t signs = 0u;
        std::uint32_t less = 0u;
        std::uint32_t compared[6] = {};
        for (std::size_t i = 0ul; i < TVec::size(); ++i) {
            const std::int32_t ai = values[(first + i) % values.size()];
            const std::int32_t bi = values[(first * 3ul + 1ul + i) % values.size()];
            signs |= (static_cast<std::uint32_t>(ai) >> 31u) << i;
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
        std::int32_t lanesOfMask[TVec::size()];
        lanes::store(trimd::convert<TVec>(lessMask), lanesOfMask);
        for (std::size_t i = 0ul; i < TVec::size(); ++i) {
            const bool set = ((less >> i) & 1u) != 0u;
            ASSERT_EQ(lessMask.test(i), set);
            ASSERT_EQ(lanesOfMask[i], set ? -1 : 0);
        }
    }
    const TVec zero{};
    const TVec ones = (zero == zero);
    ASSERT_FALSE(trimd::convert<TMask>(zero).any());
    ASSERT_FALSE(trimd::convert<TMask>(zero).all());
    ASSERT_TRUE(trimd::convert<TMask>(ones).any());
    ASSERT_TRUE(trimd::convert<TMask>(ones).all());
    ASSERT_EQ(trimd::convert<TMask>(ones).data, full);
    ASSERT_EQ(TMask::size(), TVec::size());
}

template<typename TVec>
class ConversionTest : public ::testing::Test {};

TYPED_TEST_SUITE(ConversionTest, lanes::ConvertibleTypes, );

// convert to the integer vector is x86's cvttps2dq on every backend (INT32_MIN for NaN and out of range), convert to the
// float vector rounds in the current rounding mode as the scalar cast does (nearest-even by default, which this run is
// in), bitcast keeps the bits.
TYPED_TEST(ConversionTest, EveryElementIsTheScalarConversion) {
    using TVec = typename TypeParam::Float;
    using IVec = typename TypeParam::Int;
    static_assert(IVec::size() == TVec::size(), "same width");
    static_assert(IVec::model() == TVec::model(), "same FP model");
    constexpr std::size_t n = TVec::size();
    std::vector<float> floats = lanes::values<float>(97ul, 0xC0DEu);
    for (float extra : {2147483520.0f, 2147483648.0f, -2147483648.0f, -2147483904.0f, 0.5f, -0.5f, 1.5f, -1.5f}) {
        floats.push_back(extra);
    }
    const std::vector<std::int32_t> ints = lanes::integers(97ul, 0xFEEDu);
    for (std::size_t first = 0ul; first < floats.size(); ++first) {
        const TVec f = lanes::load<TVec>(floats, first);
        const IVec k = lanes::load<IVec>(ints, first);
        std::int32_t truncated[n];
        std::int32_t fbits[n];
        float converted[n];
        float kbits[n];
        lanes::store(trimd::convert<IVec>(f), truncated);
        lanes::store(trimd::bitcast<IVec>(f), fbits);
        lanes::store(trimd::convert<TVec>(k), converted);
        lanes::store(trimd::bitcast<TVec>(k), kbits);
        for (std::size_t i = 0ul; i < n; ++i) {
            const float x = floats[(first + i) % floats.size()];
            const std::int32_t m = ints[(first + i) % ints.size()];
            const std::int32_t expected = (std::fabs(x) < 2147483648.0f) ? static_cast<std::int32_t>(x) : -2147483647 - 1;
            ASSERT_EQ(truncated[i], expected) << "convert(" << x << ")";
            ASSERT_EQ(trimd::convert<std::int32_t>(x), expected) << "convert<std::int32_t>(" << x << ")";
            ASSERT_EQ(fbits[i], trimd::bitcast<std::int32_t>(x));
            ASSERT_TRUE(lanes::sameBits(converted[i], static_cast<float>(m))) << "convert(" << m << ")";
            ASSERT_EQ(trimd::bitcast<std::int32_t>(kbits[i]), m);
        }
    }
}

// The integer vector's AND, OR and XOR of two broadcast floats' bits, and of two broadcast integers, hold the two values'
// bits in every lane.
TYPED_TEST(ConversionTest, BitOperationsOfTwoBitcastBroadcastsAreTheValuesBits) {
    using TVec = typename TypeParam::Float;
    using IVec = typename TypeParam::Int;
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
            const IVec a = trimd::bitcast<IVec>(TVec{operands[0]});
            const IVec b = trimd::bitcast<IVec>(TVec{operands[1]});
            const IVec c{trimd::bitcast<std::int32_t>(x)};
            const IVec d{trimd::bitcast<std::int32_t>(y)};
            std::int32_t r[6][n];
            lanes::store(a & b, r[0]);
            lanes::store(a | b, r[1]);
            lanes::store(a ^ b, r[2]);
            lanes::store(c & d, r[3]);
            lanes::store(c | d, r[4]);
            lanes::store(c ^ d, r[5]);
            std::uint32_t results[6][n];
            std::memcpy(results, r, sizeof(r));
            for (std::size_t i = 0ul; i < n; ++i) {
                ASSERT_EQ(results[0][i], x & y);
                ASSERT_EQ(results[1][i], x | y);
                ASSERT_EQ(results[2][i], x ^ y);
                ASSERT_EQ(results[3][i], x & y);
                ASSERT_EQ(results[4][i], x | y);
                ASSERT_EQ(results[5][i], x ^ y);
            }
        }
    }
}

}  // namespace

TRIMD_IGNORE_GLOBAL_CONSTRUCTORS_POP

TRIMD_PRECISE_FP_END
