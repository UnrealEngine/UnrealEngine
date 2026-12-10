// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// The one-lane types compare to the bit, so the TU is one Precise region.
#include "trimdtests/FPRegions.h"

#include "trimd/FPModel.h"

TRIMD_PRECISE_FP_BEGIN

#include "trimdtests/Defs.h"

#include "trimd/TRiMD.h"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <type_traits>
#include <utility>
#include <vector>

TRIMD_IGNORE_GLOBAL_CONSTRUCTORS_PUSH

namespace {

template<typename TVec, trimd::FPModel Mode>
struct LaneOfIs {
    static_assert(TVec::model() == Mode, "");
    static_assert(trimd::LaneOf<TVec>::size() == 1ul, "");
    static_assert(std::is_same<typename trimd::LaneOf<TVec>::value_type, typename TVec::value_type>::value, "");
    static_assert(trimd::LaneOf<TVec>::model() == TVec::model(), "");
    static_assert(std::is_same<trimd::LaneOf<trimd::LaneOf<TVec>>, trimd::LaneOf<TVec>>::value, "");
    static constexpr bool value = true;
};

template<typename TPrecise, typename TFast>
struct BothModels {
    static_assert(LaneOfIs<TPrecise, trimd::FPModel::Precise>::value, "");
    static_assert(LaneOfIs<TFast, trimd::FPModel::Fast>::value, "");
    static_assert(!std::is_same<trimd::LaneOf<TPrecise>, trimd::LaneOf<TFast>>::value, "");
    static constexpr bool value = true;
};

template<typename TLane>
struct HasValue {
    template<typename T>
    static std::true_type test(decltype(std::declval<const T&>().value())*);
    template<typename>
    static std::false_type test(...);
    static constexpr bool value = decltype(test<TLane>(nullptr))::value;
};

bool sameBits(float a, float b) {
    return std::memcmp(&a, &b, sizeof(float)) == 0;
}

// Two NaNs agree whatever their bits: no instruction promises a NaN's payload.
bool same(float a, float b) {
    return sameBits(a, b) || (std::isnan(a) && std::isnan(b));
}

std::vector<float> operands() {
    std::vector<float> values{0.0f,
                              -0.0f,
                              1.0f,
                              -1.0f,
                              0.5f,
                              -0.5f,
                              2.0f,
                              3.0f,
                              1e-30f,
                              -1e-30f,
                              1e30f,
                              -1e30f,
                              1.17549435e-38f,
                              1.0e-40f,
                              std::numeric_limits<float>::infinity(),
                              -std::numeric_limits<float>::infinity(),
                              std::numeric_limits<float>::quiet_NaN(),
                              trimd::bitcast<float>(0xFFFFFFFFu),
                              trimd::bitcast<float>(0x80000000u)};
    std::uint32_t state = 7u;
    for (int n = 0; n < 2048; ++n) {
        state += 0x9E3779B9u;
        std::uint32_t z = state;
        z = (z ^ (z >> 16u)) * 0x85EBCA6Bu;
        z = (z ^ (z >> 13u)) * 0xC2B2AE35u;
        values.push_back((static_cast<float>((z ^ (z >> 16u)) >> 8u) * (2.0f / 16777216.0f) - 1.0f) * 8.0f);
    }
    return values;
}

// `value()` is the one element as loaded, and what `sum()` reduces one lane to, for every operand.
template<typename TLane>
void valueIsTheElement() {
    static_assert(std::is_same<decltype(std::declval<const TLane&>().value()), typename TLane::value_type>::value, "");
    const std::vector<float> values = operands();
    for (std::size_t i = 0ul; i < values.size(); ++i) {
        const float x = values[i];
        const TLane loaded = TLane::fromUnalignedSource(&x);
        ASSERT_TRUE(same(loaded.value(), x)) << x;
        ASSERT_TRUE(same(loaded.value(), loaded.sum())) << x;
    }
}

}  // namespace

// Every lane type names its FP model, and the one-lane form of every lane vector is a one-lane type under that model
// over the same element, its own one-lane form: the scalar lane itself, the scalar tier, the fallback composites over
// each tier, and each ISA's own vectors.
TEST(LaneOf, EveryLaneTypeNamesItsModelAndItsOneLaneForm) {
    static_assert(BothModels<trimd::F32, trimd::F32Fast>::value, "");
    static_assert(BothModels<trimd::scalar::F128, trimd::scalar::F128Fast>::value, "");
    static_assert(BothModels<trimd::scalar::F256, trimd::scalar::F256Fast>::value, "");
    static_assert(BothModels<trimd::fallback::T512<trimd::scalar::F256>, trimd::fallback::T512<trimd::scalar::F256Fast>>::value,
                  "");
    static_assert(BothModels<trimd::F128, trimd::F128Fast>::value, "");
    static_assert(BothModels<trimd::F256, trimd::F256Fast>::value, "");
    static_assert(BothModels<trimd::F512, trimd::F512Fast>::value, "");
#if defined(TRIMD_ENABLE_SSE)
    static_assert(BothModels<trimd::sse::F128, trimd::sse::F128Fast>::value, "");
    static_assert(BothModels<trimd::sse::F256, trimd::sse::F256Fast>::value, "");
    static_assert(BothModels<trimd::fallback::T512<trimd::sse::F256>, trimd::fallback::T512<trimd::sse::F256Fast>>::value, "");
#endif  // TRIMD_ENABLE_SSE
#if defined(TRIMD_ENABLE_AVX)
    static_assert(BothModels<trimd::avx::F256, trimd::avx::F256Fast>::value, "");
    static_assert(BothModels<trimd::fallback::T512<trimd::avx::F256>, trimd::fallback::T512<trimd::avx::F256Fast>>::value, "");
#endif  // TRIMD_ENABLE_AVX
#if defined(TRIMD_ENABLE_AVX512)
    static_assert(BothModels<trimd::avx512::F512, trimd::avx512::F512Fast>::value, "");
#endif  // TRIMD_ENABLE_AVX512
#if defined(TRIMD_ENABLE_NEON)
    static_assert(BothModels<trimd::neon::F128, trimd::neon::F128Fast>::value, "");
    static_assert(BothModels<trimd::neon::F256, trimd::neon::F256Fast>::value, "");
    static_assert(BothModels<trimd::fallback::T512<trimd::neon::F256>, trimd::fallback::T512<trimd::neon::F256Fast>>::value, "");
#endif  // TRIMD_ENABLE_NEON
    SUCCEED();
}

// `trimd::F32` is the scalar lane in every build; `LaneOf` names the SSE module's one-lane form for its own vectors and
// the AVX and AVX-512 vectors stacked on them, the scalar lane for the scalar tier, for NEON and for an integer element.
TEST(LaneOf, NamesEachModulesOneLaneForm) {
    static_assert(std::is_same<trimd::F32, trimd::scalar::F32>::value, "");
    static_assert(std::is_same<trimd::F32Fast, trimd::scalar::F32Fast>::value, "");
    static_assert(std::is_same<trimd::LaneOf<trimd::scalar::F128>, trimd::scalar::F32>::value, "");
    static_assert(std::is_same<trimd::LaneOf<trimd::scalar::F256Fast>, trimd::scalar::F32Fast>::value, "");
    static_assert(std::is_same<trimd::LaneOf<trimd::fallback::T512<trimd::scalar::F256>>, trimd::scalar::F32>::value, "");
    static_assert(std::is_same<trimd::LaneOf<trimd::scalar::F32>, trimd::scalar::F32>::value, "");
    static_assert(std::is_same<trimd::LaneOf<trimd::scalar::T32<std::int32_t>>, trimd::scalar::T32<std::int32_t>>::value, "");
    static_assert(std::is_same<trimd::LaneOf<trimd::scalar::T128<std::uint32_t, trimd::FPModel::Fast>>,
                               trimd::scalar::T32<std::uint32_t, trimd::FPModel::Fast>>::value,
                  "");
#if defined(TRIMD_ENABLE_SSE)
    using SSEOneLane = trimd::sse::TF128<trimd::FPModel::Precise, 1>;
    using SSEOneLaneFast = trimd::sse::TF128<trimd::FPModel::Fast, 1>;
    static_assert(std::is_same<trimd::LaneOf<trimd::sse::F128>, SSEOneLane>::value, "");
    static_assert(std::is_same<trimd::LaneOf<trimd::sse::F128Fast>, SSEOneLaneFast>::value, "");
    static_assert(std::is_same<trimd::LaneOf<trimd::sse::F256>, SSEOneLane>::value, "");
    static_assert(std::is_same<trimd::LaneOf<trimd::fallback::T512<trimd::sse::F256Fast>>, SSEOneLaneFast>::value, "");
    static_assert(std::is_same<trimd::LaneOf<SSEOneLane>, SSEOneLane>::value, "");
    static_assert(std::is_same<trimd::LaneOf<trimd::F128>, SSEOneLane>::value, "");
    #if defined(TRIMD_ENABLE_AVX)
    static_assert(std::is_same<trimd::LaneOf<trimd::avx::F256>, SSEOneLane>::value, "");
    static_assert(std::is_same<trimd::LaneOf<trimd::avx::F256Fast>, SSEOneLaneFast>::value, "");
    static_assert(std::is_same<trimd::LaneOf<trimd::fallback::T512<trimd::avx::F256>>, SSEOneLane>::value, "");
    #endif  // TRIMD_ENABLE_AVX
    #if defined(TRIMD_ENABLE_AVX512)
    static_assert(std::is_same<trimd::LaneOf<trimd::avx512::F512>, SSEOneLane>::value, "");
    static_assert(std::is_same<trimd::LaneOf<trimd::avx512::F512Fast>, SSEOneLaneFast>::value, "");
    #endif  // TRIMD_ENABLE_AVX512
#else
    static_assert(std::is_same<trimd::LaneOf<trimd::F128>, trimd::scalar::F32>::value, "");
#endif  // TRIMD_ENABLE_SSE
#if defined(TRIMD_ENABLE_NEON)
    static_assert(std::is_same<trimd::LaneOf<trimd::neon::F128>, trimd::scalar::F32>::value, "");
    static_assert(std::is_same<trimd::LaneOf<trimd::neon::F256Fast>, trimd::scalar::F32Fast>::value, "");
#endif  // TRIMD_ENABLE_NEON
    SUCCEED();
}

// The scalar lane has the element accessor in every build; the lane vectors, with no single element, have none.
TEST(LaneOf, ScalarLaneValueIsTheElement) {
    static_assert(HasValue<trimd::F32>::value, "");
    static_assert(HasValue<trimd::F32Fast>::value, "");
    static_assert(!HasValue<trimd::scalar::F128>::value, "");
    static_assert(!HasValue<trimd::scalar::F256>::value, "");
    static_assert(!HasValue<trimd::fallback::T512<trimd::scalar::F256>>::value, "");
    static_assert(!HasValue<trimd::F128>::value, "");
    static_assert(!HasValue<trimd::F256>::value, "");
    static_assert(!HasValue<trimd::F512>::value, "");
    valueIsTheElement<trimd::F32>();
    valueIsTheElement<trimd::F32Fast>();
}

#if defined(TRIMD_ENABLE_SSE) || defined(TRIMD_ENABLE_NEON)

namespace {

    #if defined(TRIMD_ENABLE_SSE)
using OneLaneFormTypes =
    ::testing::Types<trimd::sse::TF128<trimd::FPModel::Precise, 1>, trimd::sse::TF128<trimd::FPModel::Fast, 1>>;
    #else
using OneLaneFormTypes =
    ::testing::Types<trimd::neon::TF128<trimd::FPModel::Precise, 1>, trimd::neon::TF128<trimd::FPModel::Fast, 1>>;
    #endif

template<typename TLane>
struct Of;

template<template<trimd::FPModel, std::size_t, typename> class TVec, trimd::FPModel Mode, typename Meta>
struct Of<TVec<Mode, 1, Meta>> {
    using Scalar = trimd::scalar::T32<float, Mode, Meta>;
    using Vector = TVec<Mode, 4, Meta>;
};

template<typename TLane>
float bits(const TLane& v) {
    return v.value();
}

template<typename TVec>
float lane0(const TVec& v) {
    float elements[TVec::size()];
    v.unalignedStore(elements);
    return elements[0];
}

template<typename T>
class LaneOfTest : public ::testing::Test {};

TYPED_TEST_SUITE(LaneOfTest, OneLaneFormTypes, );

TYPED_TEST(LaneOfTest, Shape) {
    using Lane = TypeParam;
    using Scalar = typename Of<Lane>::Scalar;
    using Vector = typename Of<Lane>::Vector;
    static_assert(Lane::size() == 1ul, "");
    static_assert(Lane::alignment() == sizeof(float), "");
    static_assert(Lane::model() == Scalar::model(), "");
    static_assert(std::is_same<typename Lane::value_type, float>::value, "");
    static_assert(sizeof(Lane) == sizeof(Vector), "");
    static_assert(std::is_constructible<Vector, float, float, float, float>::value, "");
    static_assert(!std::is_constructible<Lane, float, float, float, float>::value, "");
    static_assert(HasValue<Lane>::value, "");
    static_assert(!HasValue<Vector>::value, "");
    SUCCEED();
}

TYPED_TEST(LaneOfTest, ValueIsTheElement) {
    valueIsTheElement<TypeParam>();
}

// The loads read one float and the stores write one: a four-byte-aligned source two floats before the end of its
// line, a destination whose neighbours stay, and a heap allocation of exactly one float (a four-lane access past it is
// a sanitizer finding).
TYPED_TEST(LaneOfTest, LoadsAndStoresOneFloat) {
    using Lane = TypeParam;
    alignas(16) float buffer[8] = {1.0f, 42.0f, 43.0f, 7.0f, 7.0f, 7.0f, 7.0f, 44.0f};
    ASSERT_EQ(Lane::fromAlignedSource(buffer + 1).value(), 42.0f);
    ASSERT_EQ(Lane::fromUnalignedSource(buffer + 2).value(), 43.0f);
    ASSERT_EQ(Lane::loadSingleValue(buffer + 7).value(), 44.0f);
    Lane v;
    v.alignedLoad(buffer + 7);
    ASSERT_EQ(v.value(), 44.0f);
    v.unalignedLoad(buffer + 1);
    ASSERT_EQ(v.value(), 42.0f);
    v.alignedStore(buffer + 3);
    v.unalignedStore(buffer + 5);
    const float expected[8] = {1.0f, 42.0f, 43.0f, 42.0f, 7.0f, 42.0f, 7.0f, 44.0f};
    ASSERT_ELEMENTS_EQ(buffer, expected, 8ul);
    std::vector<float> one(1ul, 5.0f);
    std::vector<float> out(1ul, 0.0f);
    Lane::fromAlignedSource(one.data()).alignedStore(out.data());
    ASSERT_EQ(out[0], 5.0f);
    Lane::fromUnalignedSource(one.data()).unalignedStore(out.data());
    ASSERT_EQ(out[0], 5.0f);
    ASSERT_EQ(Lane{}.value(), 0.0f);
    ASSERT_EQ(Lane{3.0f}.value(), 3.0f);
}

// Every operation over the one-lane vector form gives the scalar lane's bits for every operand, except where the shared
// body computes the arm's bits: rsqrt, the division under TRIMD_ENABLE_FAST_DIVISION and fma without the FMA feature,
// which the vector oracle below covers and which agree with the scalar lane under the other configuration.
TYPED_TEST(LaneOfTest, EveryOperationIsTheScalarLanesResult) {
    if (x87FloatMath()) {
        GTEST_SKIP() << "x87 float math does not give the scalar reference's bits";
    }
    using Lane = TypeParam;
    using Scalar = typename Of<Lane>::Scalar;
    const std::vector<float> values = operands();
    for (std::size_t i = 0ul; i < values.size(); ++i) {
        const float x = values[i];
        const float y = values[(i * 7ul + 3ul) % values.size()];
        const float z = values[(i * 13ul + 5ul) % values.size()];
        const Lane lx{x};
        const Lane ly{y};
        const Lane lz{z};
        const Scalar sx{x};
        const Scalar sy{y};
        const Scalar sz{z};
        ASSERT_TRUE(same(bits(lx + ly), bits(sx + sy))) << x << " + " << y;
        ASSERT_TRUE(same(bits(lx - ly), bits(sx - sy))) << x << " - " << y;
        ASSERT_TRUE(same(bits(lx * ly), bits(sx * sy))) << x << " * " << y;
    #ifndef TRIMD_ENABLE_FAST_DIVISION
        ASSERT_TRUE(same(bits(lx / ly), bits(sx / sy))) << x << " / " << y;
    #endif  // TRIMD_ENABLE_FAST_DIVISION
        ASSERT_TRUE(sameBits(bits(lx & ly), bits(sx & sy))) << x << " & " << y;
        ASSERT_TRUE(sameBits(bits(lx | ly), bits(sx | sy))) << x << " | " << y;
        ASSERT_TRUE(sameBits(bits(lx ^ ly), bits(sx ^ sy))) << x << " ^ " << y;
        ASSERT_TRUE(sameBits(bits(~lx), bits(~sx))) << "~" << x;
        ASSERT_TRUE(sameBits(bits(lx == ly), bits(sx == sy))) << x << " == " << y;
        ASSERT_TRUE(sameBits(bits(lx != ly), bits(sx != sy))) << x << " != " << y;
        ASSERT_TRUE(sameBits(bits(lx < ly), bits(sx < sy))) << x << " < " << y;
        ASSERT_TRUE(sameBits(bits(lx <= ly), bits(sx <= sy))) << x << " <= " << y;
        ASSERT_TRUE(sameBits(bits(lx > ly), bits(sx > sy))) << x << " > " << y;
        ASSERT_TRUE(sameBits(bits(lx >= ly), bits(sx >= sy))) << x << " >= " << y;
        ASSERT_TRUE(sameBits(bits(select(lx < ly, lx, lz)), bits(select(sx < sy, sx, sz)))) << "select " << x << " " << y;
        ASSERT_TRUE(sameBits(bits(andnot(lx < ly, lz)), bits(andnot(sx < sy, sz)))) << "andnot " << x << " " << y;
        ASSERT_TRUE(sameBits(bits(abs(lx)), bits(abs(sx)))) << "abs " << x;
        ASSERT_TRUE(sameBits(bits(-lx), bits(-sx))) << "-" << x;
        ASSERT_TRUE(sameBits(bits(copysign(lx, ly)), bits(copysign(sx, sy)))) << "copysign " << x << " " << y;
        ASSERT_TRUE(same(bits(sqrt(lx)), bits(sqrt(sx)))) << "sqrt " << x;
    #ifdef TRIMD_ENABLE_FAST_INVERSE_SQRT
        ASSERT_TRUE(same(bits(rsqrt(lx)), bits(rsqrt(sx)))) << "rsqrt " << x;
    #endif  // TRIMD_ENABLE_FAST_INVERSE_SQRT
    #ifdef TRIMD_ENABLE_FMA
        ASSERT_TRUE(same(bits(fma(lx, ly, lz)), bits(fma(sx, sy, sz)))) << "fma " << x << " " << y << " " << z;
    #endif  // TRIMD_ENABLE_FMA
        ASSERT_TRUE(same(bits(sin(lx)), bits(sin(sx)))) << "sin " << x;
        ASSERT_TRUE(same(bits(cos(lx)), bits(cos(sx)))) << "cos " << x;
        ASSERT_TRUE(same(bits(asin(lx)), bits(asin(sx)))) << "asin " << x;
        ASSERT_TRUE(same(bits(acos(lx)), bits(acos(sx)))) << "acos " << x;
        ASSERT_TRUE(same(bits(atan2(lx, ly)), bits(atan2(sx, sy)))) << "atan2 " << x << " " << y;
        Lane la{x};
        Scalar sa{x};
        la += ly;
        sa += sy;
        la *= lz;
        sa *= sz;
        la -= ly;
        sa -= sy;
        ASSERT_TRUE(same(bits(la), bits(sa))) << "compound " << x << " " << y << " " << z;
    }
}

// The one-lane form is lane 0 of its four-lane vector for every operation, including the three that compute the arm's
// bits, in every configuration.
TYPED_TEST(LaneOfTest, EveryOperationIsTheVectorsLane) {
    if (x87FloatMath()) {
        GTEST_SKIP() << "x87 float math does not give the scalar reference's bits";
    }
    using Lane = TypeParam;
    using Vector = typename Of<Lane>::Vector;
    const std::vector<float> values = operands();
    for (std::size_t i = 0ul; i < values.size(); ++i) {
        const float x = values[i];
        const float y = values[(i * 7ul + 3ul) % values.size()];
        const float z = values[(i * 13ul + 5ul) % values.size()];
        const Lane lx{x};
        const Lane ly{y};
        const Lane lz{z};
        const Vector vx{x};
        const Vector vy{y};
        const Vector vz{z};
        ASSERT_TRUE(same(bits(rsqrt(lx)), lane0(rsqrt(vx)))) << "rsqrt " << x;
        ASSERT_TRUE(same(bits(lx / ly), lane0(vx / vy))) << x << " / " << y;
        ASSERT_TRUE(same(bits(fma(lx, ly, lz)), lane0(fma(vx, vy, vz)))) << "fma " << x << " " << y << " " << z;
        ASSERT_TRUE(same(bits(sqrt(lx)), lane0(sqrt(vx)))) << "sqrt " << x;
        ASSERT_TRUE(sameBits(bits(select(lx < ly, lx, lz)), lane0(select(vx < vy, vx, vz)))) << "select " << x << " " << y;
        ASSERT_TRUE(sameBits(bits(copysign(lx, ly)), lane0(copysign(vx, vy)))) << "copysign " << x << " " << y;
        ASSERT_TRUE(same(bits(atan2(lx, ly)), lane0(atan2(vx, vy)))) << "atan2 " << x << " " << y;
    }
}

// The comparisons' masks are all ones or zero, as the vectors', so a mask drives `select` the same whichever one-lane
// type `LaneOf` names.
TYPED_TEST(LaneOfTest, ComparisonsProduceTheVectorsMasks) {
    using Lane = TypeParam;
    const float set = trimd::bitcast<float>(0xFFFFFFFFu);
    const float clear = trimd::bitcast<float>(0x00000000u);
    const Lane one{1.0f};
    const Lane two{2.0f};
    const Lane nan{std::numeric_limits<float>::quiet_NaN()};
    ASSERT_TRUE(sameBits(bits(one < two), set));
    ASSERT_TRUE(sameBits(bits(two < one), clear));
    ASSERT_TRUE(sameBits(bits(one == one), set));
    ASSERT_TRUE(sameBits(bits(one == nan), clear));
    ASSERT_TRUE(sameBits(bits(nan != nan), set));
    ASSERT_TRUE(sameBits(bits(one >= nan), clear));
    ASSERT_EQ(bits(select(one < two, one, two)), 1.0f);
    ASSERT_EQ(bits(select(two < one, one, two)), 2.0f);
}

}  // namespace

#endif  // TRIMD_ENABLE_SSE || TRIMD_ENABLE_NEON

TRIMD_IGNORE_GLOBAL_CONSTRUCTORS_POP

TRIMD_PRECISE_FP_END
