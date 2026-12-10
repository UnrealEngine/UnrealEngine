// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "trimdtests/Defs.h"

#include "trimd/TRiMD.h"

#include <cstdint>
#include <cstring>
#include <limits>
#include <type_traits>

TRIMD_IGNORE_GLOBAL_CONSTRUCTORS_PUSH

namespace {

using T32Types = ::testing::Types<trimd::scalar::F32, trimd::scalar::F32Fast>;

template<typename TF32>
TF32 frombits(uint32_t bits) {
    return TF32{trimd::bitcast<float>(bits)};
}

bool equal(const trimd::scalar::F32& lhs, const trimd::scalar::F32& rhs) {
    return (std::memcmp(&lhs.data, &rhs.data, sizeof(lhs.data)) == 0);
}

bool equal(const trimd::scalar::F32Fast& lhs, const trimd::scalar::F32Fast& rhs) {
    return (std::memcmp(&lhs.data, &rhs.data, sizeof(lhs.data)) == 0);
}

template<typename T>
class T32Test : public ::testing::Test {
protected:
    using T32 = T;
};

TYPED_TEST_SUITE(T32Test, T32Types, );

TYPED_TEST(T32Test, CheckSize) {
    ASSERT_EQ(TestFixture::T32::size(), 1ul);
    ASSERT_EQ(TestFixture::T32::alignment(), sizeof(float));
}

TYPED_TEST(T32Test, Equality) {
    using F32 = typename TestFixture::T32;
    F32 v1{1.0f};
    F32 v2{1.0f};
    F32 v3{1.5f};

    F32 set = frombits<F32>(0xFFFFFFFFu);
    F32 clear = frombits<F32>(0x00000000u);

    ASSERT_TRUE(equal(v1 == v2, set));
    ASSERT_TRUE(equal(v1 == v3, clear));

    // A NaN is equal to nothing, itself included.
    F32 vnan{std::numeric_limits<float>::quiet_NaN()};
    ASSERT_TRUE(equal(v1 == vnan, clear));
    ASSERT_TRUE(equal(vnan == vnan, clear));
}

TYPED_TEST(T32Test, Inequality) {
    using F32 = typename TestFixture::T32;
    F32 v1{1.0f};
    F32 v2{1.0f};
    F32 v3{1.5f};

    F32 set = frombits<F32>(0xFFFFFFFFu);
    F32 clear = frombits<F32>(0x00000000u);

    ASSERT_TRUE(equal(v1 != v2, clear));
    ASSERT_TRUE(equal(v1 != v3, set));

    // A NaN differs from everything, itself included (the unordered comparison).
    F32 vnan{std::numeric_limits<float>::quiet_NaN()};
    ASSERT_TRUE(equal(v1 != vnan, set));
    ASSERT_TRUE(equal(vnan != vnan, set));
}

TYPED_TEST(T32Test, LessThan) {
    using F32 = typename TestFixture::T32;
    F32 v1{1.0f};
    F32 v2{1.0f};
    F32 v3{2.0f};
    F32 v4{0.5f};

    ASSERT_TRUE(equal(v1 < v2, frombits<F32>(0x00000000u)));
    ASSERT_TRUE(equal(v1 < v3, frombits<F32>(0xFFFFFFFFu)));
    ASSERT_TRUE(equal(v1 < v4, frombits<F32>(0x00000000u)));
}

TYPED_TEST(T32Test, LessThanOrEqual) {
    using F32 = typename TestFixture::T32;
    F32 v1{1.0f};
    F32 v2{1.0f};
    F32 v3{2.0f};
    F32 v4{0.5f};

    ASSERT_TRUE(equal(v1 <= v2, frombits<F32>(0xFFFFFFFFu)));
    ASSERT_TRUE(equal(v1 <= v3, frombits<F32>(0xFFFFFFFFu)));
    ASSERT_TRUE(equal(v1 <= v4, frombits<F32>(0x00000000u)));
}

TYPED_TEST(T32Test, GreaterThan) {
    using F32 = typename TestFixture::T32;
    F32 v1{1.0f};
    F32 v2{1.0f};
    F32 v3{2.0f};
    F32 v4{0.5f};

    ASSERT_TRUE(equal(v1 > v2, frombits<F32>(0x00000000u)));
    ASSERT_TRUE(equal(v1 > v3, frombits<F32>(0x00000000u)));
    ASSERT_TRUE(equal(v1 > v4, frombits<F32>(0xFFFFFFFFu)));
}

TYPED_TEST(T32Test, GreaterThanOrEqual) {
    using F32 = typename TestFixture::T32;
    F32 v1{1.0f};
    F32 v2{1.0f};
    F32 v3{2.0f};
    F32 v4{0.5f};

    ASSERT_TRUE(equal(v1 >= v2, frombits<F32>(0xFFFFFFFFu)));
    ASSERT_TRUE(equal(v1 >= v3, frombits<F32>(0x00000000u)));
    ASSERT_TRUE(equal(v1 >= v4, frombits<F32>(0xFFFFFFFFu)));
}

TYPED_TEST(T32Test, BitwiseAND) {
    using F32 = typename TestFixture::T32;
    F32 v{3.0f};

    ASSERT_TRUE(equal(v & frombits<F32>(0xFFFFFFFFu), v));
    ASSERT_TRUE(equal(v & frombits<F32>(0x00000000u), F32{0.0f}));
    ASSERT_TRUE(equal(v & frombits<F32>(0x80000000u), F32{0.0f}));
    ASSERT_TRUE(equal(F32{-3.0f} & frombits<F32>(0x80000000u), F32{-0.0f}));
}

TYPED_TEST(T32Test, BitwiseOR) {
    using F32 = typename TestFixture::T32;
    ASSERT_TRUE(equal(F32{0.0f} | F32{2.0f}, F32{2.0f}));
    ASSERT_TRUE(equal(F32{2.0f} | frombits<F32>(0x80000000u), F32{-2.0f}));
}

TYPED_TEST(T32Test, BitwiseXOR) {
    using F32 = typename TestFixture::T32;
    ASSERT_TRUE(equal(F32{2.0f} ^ F32{2.0f}, F32{0.0f}));
    ASSERT_TRUE(equal(F32{2.0f} ^ frombits<F32>(0x80000000u), F32{-2.0f}));
}

TYPED_TEST(T32Test, BitwiseNOT) {
    using F32 = typename TestFixture::T32;
    F32 v1 = frombits<F32>(0x00000000u);
    F32 v2 = frombits<F32>(0xFFFFFFFFu);

    ASSERT_TRUE(equal(~v1, v2));
    ASSERT_TRUE(equal(~v2, v1));
}

TYPED_TEST(T32Test, ConstructFromSingleValue) {
    typename TestFixture::T32 v{42.0f};
    ASSERT_EQ(v.data, 42.0f);
    typename TestFixture::T32 zero;
    ASSERT_EQ(zero.data, 0.0f);
}

TYPED_TEST(T32Test, FromAlignedSource) {
    alignas(TestFixture::T32::alignment()) const float expected[] = {1.0f};
    auto v = TestFixture::T32::fromAlignedSource(expected);

    alignas(TestFixture::T32::alignment()) float result[TestFixture::T32::size()];
    v.alignedStore(result);

    ASSERT_ELEMENTS_EQ(result, expected, TestFixture::T32::size());
}

TYPED_TEST(T32Test, AlignedLoadStore) {
    alignas(TestFixture::T32::alignment()) const float expected[] = {1.0f};
    typename TestFixture::T32 v;
    v.alignedLoad(expected);

    alignas(TestFixture::T32::alignment()) float result[TestFixture::T32::size()];
    v.alignedStore(result);

    ASSERT_ELEMENTS_EQ(result, expected, TestFixture::T32::size());
}

TYPED_TEST(T32Test, FromUnalignedSource) {
    const float expected[] = {1.0f};
    auto v = TestFixture::T32::fromUnalignedSource(expected);

    float result[TestFixture::T32::size()];
    v.unalignedStore(result);

    ASSERT_ELEMENTS_EQ(result, expected, TestFixture::T32::size());
}

TYPED_TEST(T32Test, UnalignedLoadStore) {
    const float expected[] = {1.0f};
    typename TestFixture::T32 v;
    v.unalignedLoad(expected);

    float result[TestFixture::T32::size()];
    v.unalignedStore(result);

    ASSERT_ELEMENTS_EQ(result, expected, TestFixture::T32::size());
}

// The loads read one element and the stores write one: the neighbours of a wider buffer are untouched.
TYPED_TEST(T32Test, LoadSingleValue) {
    const float source[] = {42.0f, 43.0f};
    auto v = TestFixture::T32::loadSingleValue(source);
    ASSERT_TRUE(equal(v, typename TestFixture::T32{42.0f}));

    float result[] = {0.0f, 7.0f};
    v.unalignedStore(result);
    ASSERT_EQ(result[0], 42.0f);
    ASSERT_EQ(result[1], 7.0f);
}

TYPED_TEST(T32Test, Sum) {
    typename TestFixture::T32 v{10.0f};
    ASSERT_EQ(v.sum(), 10.0f);
}

TYPED_TEST(T32Test, CompoundAssignmentAdd) {
    typename TestFixture::T32 v1{1.0f};
    typename TestFixture::T32 v2{3.0f};
    v1 += v2;
    ASSERT_TRUE(equal(v1, typename TestFixture::T32{4.0f}));
}

TYPED_TEST(T32Test, CompoundAssignmentSub) {
    typename TestFixture::T32 v1{1.0f};
    typename TestFixture::T32 v2{3.0f};
    v1 -= v2;
    ASSERT_TRUE(equal(v1, typename TestFixture::T32{-2.0f}));
}

TYPED_TEST(T32Test, CompoundAssignmentMul) {
    typename TestFixture::T32 v1{2.0f};
    typename TestFixture::T32 v2{3.0f};
    v1 *= v2;
    ASSERT_TRUE(equal(v1, typename TestFixture::T32{6.0f}));
}

TYPED_TEST(T32Test, CompoundAssignmentDiv) {
    typename TestFixture::T32 v1{3.0f};
    typename TestFixture::T32 v2{2.0f};
    v1 /= v2;
    ASSERT_TRUE(equal(v1, typename TestFixture::T32{1.5f}));
}

TYPED_TEST(T32Test, OperatorAdd) {
    typename TestFixture::T32 v1{1.0f};
    typename TestFixture::T32 v2{3.0f};
    ASSERT_TRUE(equal(v1 + v2, typename TestFixture::T32{4.0f}));
}

TYPED_TEST(T32Test, OperatorSub) {
    typename TestFixture::T32 v1{1.0f};
    typename TestFixture::T32 v2{3.0f};
    ASSERT_TRUE(equal(v1 - v2, typename TestFixture::T32{-2.0f}));
}

TYPED_TEST(T32Test, OperatorMul) {
    typename TestFixture::T32 v1{2.0f};
    typename TestFixture::T32 v2{3.0f};
    ASSERT_TRUE(equal(v1 * v2, typename TestFixture::T32{6.0f}));
}

TYPED_TEST(T32Test, OperatorDiv) {
    typename TestFixture::T32 v1{3.0f};
    typename TestFixture::T32 v2{2.0f};
    ASSERT_TRUE(equal(v1 / v2, typename TestFixture::T32{1.5f}));
}

// The quotient is the scalar division's: the one-lane form has no reciprocal estimate to trade it for.
TYPED_TEST(T32Test, DivisionMatchesTheScalarQuotient) {
    const float dividends[] = {1.0f, 7.0f, 1e-3f, 3.0f};
    const float divisors[] = {3.0f, 9.0f, 7.0f, 1e7f};
    for (std::size_t i = 0ul; i < 4ul; ++i) {
        const auto quotient = typename TestFixture::T32{dividends[i]} / typename TestFixture::T32{divisors[i]};
        ASSERT_EQ(quotient.data, dividends[i] / divisors[i]);
    }
}

TYPED_TEST(T32Test, Abs) {
    using F32 = typename TestFixture::T32;
    ASSERT_TRUE(equal(abs(F32{-1.0f}), F32{1.0f}));
    ASSERT_TRUE(equal(abs(F32{2.0f}), F32{2.0f}));
    ASSERT_TRUE(equal(abs(F32{-0.0f}), F32{0.0f}));
}

TYPED_TEST(T32Test, AndNot) {
    using F32 = typename TestFixture::T32;
    F32 v{3.0f};
    ASSERT_TRUE(equal(andnot(frombits<F32>(0x00000000u), v), v));
    ASSERT_TRUE(equal(andnot(frombits<F32>(0xFFFFFFFFu), v), F32{0.0f}));
}

TYPED_TEST(T32Test, Rsqrt) {
    using F32 = typename TestFixture::T32;
    const float squares[] = {1.0f, 2.0f, 3.0f, 9.0f};
    const float expected[] = {1.0f, 0.70710678f, 0.57735026f, 0.33333333f};
#ifdef TRIMD_ENABLE_FAST_INVERSE_SQRT
    static constexpr float threshold = 0.0004f;
#else
    static constexpr float threshold = 0.0002f;
#endif  // TRIMD_ENABLE_FAST_INVERSE_SQRT
    for (std::size_t i = 0ul; i < 4ul; ++i) {
        ASSERT_TRUE(near(rsqrt(F32{squares[i]}), F32{expected[i]}, threshold));
    }
}

TYPED_TEST(T32Test, Fma) {
    using F32 = typename TestFixture::T32;
    ASSERT_TRUE(equal(fma(F32{2.0f}, F32{3.0f}, F32{4.0f}), F32{10.0f}));
}

}  // namespace

// Both models alias the scalar lane in every build, and the two are distinct types: a template instantiated over
// each is two symbols.
TEST(T32Test, ModelsAreDistinctTypesAliasedInEveryBuild) {
    static_assert(std::is_same<trimd::F32, trimd::scalar::T32<float, trimd::FPModel::Precise>>::value, "");
    static_assert(std::is_same<trimd::F32Fast, trimd::scalar::T32<float, trimd::FPModel::Fast>>::value, "");
    static_assert(!std::is_same<trimd::F32, trimd::F32Fast>::value, "");
    static_assert(std::is_same<trimd::F32::value_type, float>::value, "");
    static_assert(std::is_same<trimd::I32, trimd::scalar::T32<std::int32_t, trimd::FPModel::Precise>>::value, "");
    static_assert(std::is_same<trimd::I32Fast, trimd::scalar::T32<std::int32_t, trimd::FPModel::Fast>>::value, "");
    static_assert(!std::is_same<trimd::I32, trimd::I32Fast>::value, "");
    static_assert(std::is_same<trimd::I32::value_type, std::int32_t>::value, "");
    static_assert(std::is_same<trimd::LaneOf<trimd::I128>, trimd::I32>::value, "");
    static_assert(std::is_same<trimd::LaneOf<trimd::I128Fast>, trimd::I32Fast>::value, "");
    SUCCEED();
}

// An integer element compares as an integer: -1 is below 1, and the unsigned 0x80000000 is above 1, where the same
// bits read as floats are a NaN and a negative zero.
TEST(T32Test, IntegerElementsCompareAsIntegers) {
    using I32 = trimd::I32;
    using U32 = trimd::scalar::T32<std::uint32_t>;
    const auto allOnes = static_cast<std::int32_t>(0xFFFFFFFFu);
    EXPECT_EQ((I32{-1} < I32{1}).data, allOnes);
    EXPECT_EQ((I32{-1} <= I32{1}).data, allOnes);
    EXPECT_EQ((I32{1} > I32{-1}).data, allOnes);
    EXPECT_EQ((I32{1} >= I32{-1}).data, allOnes);
    EXPECT_EQ((I32{-1} == I32{-1}).data, allOnes);
    EXPECT_EQ((I32{-1} != I32{-1}).data, 0);
    EXPECT_EQ((U32{0x80000000u} > U32{1u}).data, 0xFFFFFFFFu);
    EXPECT_EQ((U32{0x80000000u} < U32{1u}).data, 0u);
    EXPECT_EQ((U32{0x80000000u} == U32{0u}).data, 0u);
    EXPECT_EQ(select(U32{0x80000000u} > U32{1u}, U32{7u}, U32{9u}).data, 7u);
}

TRIMD_IGNORE_GLOBAL_CONSTRUCTORS_POP
