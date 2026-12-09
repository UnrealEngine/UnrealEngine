// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "tdmtests/Defs.h"
#include "tdmtests/Helpers.h"

#include "tdm/TDM.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <initializer_list>
#include <limits>
#include <random>
#include <vector>

static_assert(TDM_INLINE_POLICY == TDM_INLINE_POLICY_NORMAL, "a translation unit that sets no policy reads the normal one");

TEST(ComputationsTest, NegateVec) {
    tdm::vec4<int> v{-2, -5, 1, 3};
    ASSERT_EQ(-v, tdm::vec4<int>(2, 5, -1, -3));
    ASSERT_EQ(tdm::negate(v), tdm::vec4<int>(2, 5, -1, -3));
}

TEST(ComputationsTest, NegateQuat) {
    tdm::quat<float> q{0.2f, 0.3f, -0.1f, -0.5f};
    ASSERT_EQ(-q, tdm::quat<float>(-0.2f, -0.3f, 0.1f, 0.5f));
    ASSERT_EQ(tdm::negate(q), tdm::quat<float>(-0.2f, -0.3f, 0.1f, 0.5f));
}

TEST(ComputationsTest, NegateMat) {
    tdm::vec4<int> v{-2, -5, 1, 3};
    tdm::mat4<int> m{v, v, v, v};
    auto nm = -m;
    tdm::vec4<int> expected{2, 5, -1, -3};
    ASSERT_EQ(nm[0], expected);
    ASSERT_EQ(nm[1], expected);
    ASSERT_EQ(nm[2], expected);
    ASSERT_EQ(nm[3], expected);
    ASSERT_EQ(nm, tdm::negate(m));
}

TEST(ComputationsTest, CrossProduct) {
    tdm::vec3<int> v1{1, 2, 3};
    tdm::vec3<int> v2{4, 5, 6};
    auto res = tdm::cross(v1, v2);
    ASSERT_EQ(res, tdm::vec3<int>(-3, 6, -3));
}

TEST(ComputationsTest, DotProduct) {
    tdm::vec4<int> v1{1, 2, 3, 4};
    tdm::vec4<int> v2{5, 6, 7, 8};
    auto res = tdm::dot(v1, v2);
    ASSERT_EQ(res, 70);
}

TEST(ComputationsTest, QuatDotProduct) {
    tdm::quat<float> q1{0.1f, 0.2f, 0.3f, -0.5f};
    tdm::quat<float> q2{-0.1f, -0.2f, -0.3f, 0.5f};
    ASSERT_NEAR(tdm::dot(q1, q2), -0.39f, 0.0001f);
}

TEST(ComputationsTest, LengthVec) {
    tdm::vec4<float> v{0.5f, -0.78f, 0.12f, 1.0f};
    ASSERT_NEAR(tdm::length(v), 1.3685f, 0.0001f);
}

TEST(ComputationsTest, LengthQuat) {
    tdm::quat<float> q{0.1f, -0.2f, 0.3f, 0.25f};
    ASSERT_NEAR(tdm::length(q), 0.45f, 0.0001f);
}

TEST(ComputationsTest, NormalizeVec) {
    tdm::vec4<float> v{0.5f, -0.5f, -0.2f, 1.0f};
    auto normalized = tdm::normalize(v);
    ASSERT_NEAR(normalized[0], 0.4029f, 0.0001f);
    ASSERT_NEAR(normalized[1], -0.4029f, 0.0001f);
    ASSERT_NEAR(normalized[2], -0.1611f, 0.0001f);
    ASSERT_NEAR(normalized[3], 0.8058f, 0.0001f);
    // Make sure original vector remains untouched
    ASSERT_NEAR(v[0], 0.5f, 0.0001f);
    ASSERT_NEAR(v[1], -0.5f, 0.0001f);
    ASSERT_NEAR(v[2], -0.2f, 0.0001f);
    ASSERT_NEAR(v[3], 1.0f, 0.0001f);
}

TEST(ComputationsTest, NormalizeQuat) {
    const tdm::quat<float> q{0.1f, -0.2f, 0.3f, 0.25f};
    const auto normalized = tdm::normalize(q);
    ASSERT_NEAR(normalized.x, 0.2222f, 0.0001f);
    ASSERT_NEAR(normalized.y, -0.4444f, 0.0001f);
    ASSERT_NEAR(normalized.z, 0.6666f, 0.0001f);
    ASSERT_NEAR(normalized.w, 0.5555f, 0.0001f);
}

TEST(ComputationsTest, ConjugateQuat) {
    const tdm::quat<float> q{0.1f, -0.2f, 0.3f, 0.25f};
    const auto conj = tdm::conjugate(q);
    ASSERT_EQ(conj.x, -0.1f);
    ASSERT_EQ(conj.y, 0.2f);
    ASSERT_EQ(conj.z, -0.3f);
    ASSERT_EQ(conj.w, 0.25f);
}

TEST(ComputationsTest, InverseQuat) {
    const tdm::quat<float> q{0.1f, -0.2f, 0.3f, 0.25f};
    const auto inv = tdm::inverse(q);
    ASSERT_NEAR(inv.x, -0.49382716049382713f, 0.0001f);
    ASSERT_NEAR(inv.y, 0.9876543209876543f, 0.0001f);
    ASSERT_NEAR(inv.z, -1.4814814814814814f, 0.0001f);
    ASSERT_NEAR(inv.w, 1.2345679012345678f, 0.0001f);
}

TEST(ComputationsTest, Lerp) {
    tdm::quat<float> q1{0.1f, 0.2f, 0.3f, -0.5f};
    tdm::quat<float> q2{-0.1f, -0.2f, -0.3f, 0.25f};
    const auto lerped = tdm::lerp(q1, q2, 0.4f);
    ASSERT_NEAR(lerped.x, 0.01999f, 0.0001f);
    ASSERT_NEAR(lerped.y, 0.03999f, 0.0001f);
    ASSERT_NEAR(lerped.z, 0.06f, 0.0001f);
    ASSERT_NEAR(lerped.w, -0.2f, 0.0001f);
}

TEST(ComputationsTest, Slerp) {
    tdm::quat<float> q1{0.1f, 0.2f, 0.3f, -0.5f};
    tdm::quat<float> q2{-0.1f, -0.2f, -0.3f, 0.25f};
    const auto slerped = tdm::slerp(q1, q2, 0.4f);
    ASSERT_NEAR(slerped.x, 0.12467f, 0.0001f);
    ASSERT_NEAR(slerped.y, 0.24934f, 0.0001f);
    ASSERT_NEAR(slerped.z, 0.37402f, 0.0001f);
    ASSERT_NEAR(slerped.w, -0.4943f, 0.0001f);
}

TEST(ComputationsTest, SlerpFallbackToLerp) {
    tdm::quat<float> q1{0.5f, 0.5f, 0.5f, 0.5f};
    tdm::quat<float> q2{0.75f, 0.75f, 0.75f, 0.75f};
    const auto slerped = tdm::slerp(q1, q2, 0.4f);
    ASSERT_NEAR(slerped.x, 0.60f, 0.0001f);
    ASSERT_NEAR(slerped.y, 0.60f, 0.0001f);
    ASSERT_NEAR(slerped.z, 0.60f, 0.0001f);
    ASSERT_NEAR(slerped.w, 0.60f, 0.0001f);
}

TEST(ComputationsTest, TransposeSquare) {
    tdm::vec4<int> v{1, 2, 3, 4};
    tdm::mat4<int> m{v, v, v, v};
    auto transposed = tdm::transpose(m);
    ASSERT_EQ(transposed[0], tdm::vec4<int>(1, 1, 1, 1));
    ASSERT_EQ(transposed[1], tdm::vec4<int>(2, 2, 2, 2));
    ASSERT_EQ(transposed[2], tdm::vec4<int>(3, 3, 3, 3));
    ASSERT_EQ(transposed[3], tdm::vec4<int>(4, 4, 4, 4));
}

TEST(ComputationsTest, TransposeNonSquare) {
    tdm::mat<4, 2, int> m{
        tdm::vec2<int>{1, 1},
        tdm::vec2<int>{2, 2},
        tdm::vec2<int>{3, 3},
        tdm::vec2<int>{4, 4}
    };
    tdm::mat<2, 4, int> transposed = tdm::transpose(m);
    ASSERT_EQ(transposed[0], tdm::vec4<int>(1, 2, 3, 4));
    ASSERT_EQ(transposed[1], tdm::vec4<int>(1, 2, 3, 4));
}

TEST(ComputationsTest, DeterminantMat2) {
    tdm::mat2<int> m{
        tdm::vec2<int>{1, 2},
        tdm::vec2<int>{3, 4}
    };
    auto res = tdm::determinant(m);
    ASSERT_EQ(res, -2);
}

TEST(ComputationsTest, DeterminantMat3) {
    tdm::mat3<int> m{
        tdm::vec3<int>{2, -3, 1 },
        tdm::vec3<int>{2, 0,  -1},
        tdm::vec3<int>{1, 4,  5 }
    };
    auto res = tdm::determinant(m);
    ASSERT_EQ(res, 49);
}

TEST(ComputationsTest, DeterminantMat4) {
    tdm::mat4<int> m{
        tdm::vec4<int>{4, 3,  2,  2},
        tdm::vec4<int>{0, 1,  -3, 3},
        tdm::vec4<int>{0, -1, 3,  3},
        tdm::vec4<int>{0, 3,  1,  1}
    };
    auto res = tdm::determinant(m);
    ASSERT_EQ(res, -240);
}

TEST(ComputationsTest, DeterminantMat5) {
    tdm::mat<5, 5, int> m{
        tdm::vec<5, int>{1,  2, 3,  3, 5},
        tdm::vec<5, int>{3,  2, 1,  2, 2},
        tdm::vec<5, int>{1,  2, 3,  4, 5},
        tdm::vec<5, int>{-1, 0, -8, 1, 2},
        tdm::vec<5, int>{7,  2, 1,  3, 2}
    };
    auto res = tdm::determinant(m);
    ASSERT_EQ(res, -224);
}

TEST(ComputationsTest, InverseMat1) {
    tdm::mat<1, 1, float> m{tdm::vec<1, float>{5.0f}};
    auto mi = tdm::inverse(m);
    tdm::mat<1, 1, float> expected{tdm::vec<1, float>{0.2f}};
    for (tdm::dim_t y = 0u; y < m.rows(); ++y) {
        for (tdm::dim_t x = 0u; x < m.columns(); ++x) {
            ASSERT_NEAR(mi[y][x], expected[y][x], 0.0001f);
        }
    }
}

TEST(ComputationsTest, InverseLUMat1) {
    tdm::mat<1, 1, float> m{tdm::vec<1, float>{5.0f}};
    auto mi = tdm::lu::inverse(m);
    tdm::mat<1, 1, float> expected{tdm::vec<1, float>{0.2f}};
    for (tdm::dim_t y = 0u; y < m.rows(); ++y) {
        for (tdm::dim_t x = 0u; x < m.columns(); ++x) {
            ASSERT_NEAR(mi[y][x], expected[y][x], 0.0001f);
        }
    }
}

// A unimodular matrix of small integers: its determinant and every cofactor are exact in float, so the inverse is
// the integer adjoint to the bit.
TEST(ComputationsTest, InverseMat3) {
    tdm::mat3<float> m{
        tdm::vec3<float>{1.0f, 2.0f, 3.0f},
        tdm::vec3<float>{0.0f, 1.0f, 4.0f},
        tdm::vec3<float>{5.0f, 6.0f, 0.0f}
    };
    ASSERT_EQ(tdm::determinant(m), 1.0f);
    auto mi = tdm::inverse(m);
    ASSERT_EQ(mi[0], tdm::vec3<float>(-24.0f, 18.0f, 5.0f));
    ASSERT_EQ(mi[1], tdm::vec3<float>(20.0f, -15.0f, -4.0f));
    ASSERT_EQ(mi[2], tdm::vec3<float>(-5.0f, 4.0f, 1.0f));
}

TEST(ComputationsTest, InverseMat4) {
    tdm::mat4<float> m{
        tdm::vec4<float>{0.6f, 0.2f, 0.3f, 0.4f},
        tdm::vec4<float>{0.2f, 0.7f, 0.5f, 0.3f},
        tdm::vec4<float>{0.3f, 0.5f, 0.7f, 0.2f},
        tdm::vec4<float>{0.4f, 0.3f, 0.2f, 0.6f}
    };
    auto mi = tdm::inverse(m);
    tdm::mat4<float> expected{
        tdm::vec4<float>{3.9649f,  1.4035f,  -1.9298f, -2.7017f},
        tdm::vec4<float>{1.4035f,  3.8596f,  -2.8070f, -1.9298f},
        tdm::vec4<float>{-1.9298f, -2.8070f, 3.8596f,  1.4035f },
        tdm::vec4<float>{-2.7017f, -1.9298f, 1.4035f,  3.9649f }
    };
    for (tdm::dim_t y = 0u; y < m.rows(); ++y) {
        for (tdm::dim_t x = 0u; x < m.columns(); ++x) {
            ASSERT_NEAR(mi[y][x], expected[y][x], 0.0001f);
        }
    }
}

TEST(ComputationsTest, InverseLUMat4) {
    tdm::mat4<float> m{
        tdm::vec4<float>{0.6f, 0.2f, 0.3f, 0.4f},
        tdm::vec4<float>{0.2f, 0.7f, 0.5f, 0.3f},
        tdm::vec4<float>{0.3f, 0.5f, 0.7f, 0.2f},
        tdm::vec4<float>{0.4f, 0.3f, 0.2f, 0.6f}
    };
    auto mi = tdm::lu::inverse(m);
    tdm::mat4<float> expected{
        tdm::vec4<float>{3.9649f,  1.4035f,  -1.9298f, -2.7017f},
        tdm::vec4<float>{1.4035f,  3.8596f,  -2.8070f, -1.9298f},
        tdm::vec4<float>{-1.9298f, -2.8070f, 3.8596f,  1.4035f },
        tdm::vec4<float>{-2.7017f, -1.9298f, 1.4035f,  3.9649f }
    };
    for (tdm::dim_t y = 0u; y < m.rows(); ++y) {
        for (tdm::dim_t x = 0u; x < m.columns(); ++x) {
            ASSERT_NEAR(mi[y][x], expected[y][x], 0.0001f);
        }
    }
}

TEST(ComputationsTest, InverseMat7) {
    tdm::mat<7, 7, float> m{
        tdm::vec<7, float>{0.6f, 0.2f, 0.3f, 0.4f, 0.5f, 0.7f, 0.8f},
        tdm::vec<7, float>{0.2f, 0.7f, 0.5f, 0.3f, 0.4f, 0.1f, 0.6f},
        tdm::vec<7, float>{0.3f, 0.5f, 0.7f, 0.2f, 0.6f, 0.4f, 0.1f},
        tdm::vec<7, float>{0.4f, 0.3f, 0.2f, 0.6f, 0.1f, 0.5f, 0.7f},
        tdm::vec<7, float>{0.5f, 0.4f, 0.6f, 0.1f, 0.2f, 0.8f, 0.3f},
        tdm::vec<7, float>{0.7f, 0.1f, 0.4f, 0.5f, 0.8f, 0.3f, 0.2f},
        tdm::vec<7, float>{0.8f, 0.6f, 0.1f, 0.7f, 0.3f, 0.2f, 0.4f}
    };
    auto identity = m * tdm::inverse(m);
    auto expected = decltype(m)::identity();
    for (tdm::dim_t y = 0u; y < m.rows(); ++y) {
        for (tdm::dim_t x = 0u; x < m.columns(); ++x) {
            ASSERT_NEAR(identity[y][x], expected[y][x], 0.0001f);
        }
    }
}

TEST(ComputationsTest, InverseLUMat7) {
    tdm::mat<7, 7, float> m{
        tdm::vec<7, float>{0.6f, 0.2f, 0.3f, 0.4f, 0.5f, 0.7f, 0.8f},
        tdm::vec<7, float>{0.2f, 0.7f, 0.5f, 0.3f, 0.4f, 0.1f, 0.6f},
        tdm::vec<7, float>{0.3f, 0.5f, 0.7f, 0.2f, 0.6f, 0.4f, 0.1f},
        tdm::vec<7, float>{0.4f, 0.3f, 0.2f, 0.6f, 0.1f, 0.5f, 0.7f},
        tdm::vec<7, float>{0.5f, 0.4f, 0.6f, 0.1f, 0.2f, 0.8f, 0.3f},
        tdm::vec<7, float>{0.7f, 0.1f, 0.4f, 0.5f, 0.8f, 0.3f, 0.2f},
        tdm::vec<7, float>{0.8f, 0.6f, 0.1f, 0.7f, 0.3f, 0.2f, 0.4f}
    };
    auto identity = m * tdm::lu::inverse(m);
    auto expected = decltype(m)::identity();
    for (tdm::dim_t y = 0u; y < m.rows(); ++y) {
        for (tdm::dim_t x = 0u; x < m.columns(); ++x) {
            ASSERT_NEAR(identity[y][x], expected[y][x], 0.0001f);
        }
    }
}

TEST(ComputationsTest, TraceMat) {
    tdm::fmat4 m{
        tdm::fvec4{1.0f,  2.0f,  3.0f,  4.0f },
        tdm::fvec4{5.0f,  6.0f,  7.0f,  8.0f },
        tdm::fvec4{9.0f,  10.0f, 11.0f, 12.0f},
        tdm::fvec4{13.0f, 14.0f, 15.0f, 16.0f}
    };
    ASSERT_EQ(trace(m), 34.0f);
}

namespace {

template<typename T>
bool identical(T a, T b) {
    return std::memcmp(&a, &b, sizeof(T)) == 0;
}

template<typename T>
std::vector<T> floating_clamp_operands() {
    using limits = std::numeric_limits<T>;
    const T nan = limits::quiet_NaN();
    return {nan,
            -nan,
            -limits::infinity(),
            limits::lowest(),
            static_cast<T>(-1.0),
            -limits::min(),
            -limits::denorm_min(),
            static_cast<T>(-0.0),
            static_cast<T>(0.0),
            limits::denorm_min(),
            static_cast<T>(0.5),
            static_cast<T>(1.0),
            static_cast<T>(2.0),
            limits::infinity()};
}

template<typename T>
std::vector<T> integral_clamp_operands() {
    using limits = std::numeric_limits<T>;
    return {limits::min(),
            static_cast<T>(limits::min() + 1),
            static_cast<T>(limits::min() / 2),
            static_cast<T>(3),
            static_cast<T>(7),
            static_cast<T>(limits::max() / 2),
            static_cast<T>(limits::max() - 1),
            limits::max()};
}

template<typename T>
void clamp_is_min_of_max(const std::vector<T>& operands) {
    for (const T value : operands) {
        for (const T low : operands) {
            for (const T high : operands) {
                ASSERT_TRUE(identical(tdm::clamp(value, low, high), std::min(std::max(value, low), high)))
                    << value << ", " << low << ", " << high;
            }
        }
    }
}

}  // namespace

TEST(ComputationsTest, ClampIsTheMinOfTheMaxToTheBitOverFloatingOperands) {
    ASSERT_NO_FATAL_FAILURE(clamp_is_min_of_max(floating_clamp_operands<float>()));
    ASSERT_NO_FATAL_FAILURE(clamp_is_min_of_max(floating_clamp_operands<double>()));
}

TEST(ComputationsTest, ClampIsTheMinOfTheMaxOverIntegralOperands) {
    ASSERT_NO_FATAL_FAILURE(clamp_is_min_of_max(integral_clamp_operands<int>()));
    ASSERT_NO_FATAL_FAILURE(clamp_is_min_of_max(integral_clamp_operands<unsigned int>()));
    ASSERT_NO_FATAL_FAILURE(clamp_is_min_of_max(integral_clamp_operands<long long>()));
    ASSERT_NO_FATAL_FAILURE(clamp_is_min_of_max(integral_clamp_operands<std::int16_t>()));
    ASSERT_NO_FATAL_FAILURE(clamp_is_min_of_max(integral_clamp_operands<std::uint64_t>()));
}

TEST(ComputationsTest, ClampHoldsAValueToItsBounds) {
    ASSERT_EQ(tdm::clamp(-0.25f, 0.0f, 1.0f), 0.0f);
    ASSERT_EQ(tdm::clamp(0.25f, 0.0f, 1.0f), 0.25f);
    ASSERT_EQ(tdm::clamp(1.25f, 0.0f, 1.0f), 1.0f);
    ASSERT_EQ(tdm::clamp(-9, -3, 5), -3);
    ASSERT_EQ(tdm::clamp(4, -3, 5), 4);
    ASSERT_EQ(tdm::clamp(9, -3, 5), 5);
}

TEST(ComputationsTest, ClampKeepsANaNValueAndIsNotHeldByANaNBound) {
    const float nan = std::numeric_limits<float>::quiet_NaN();
    ASSERT_TRUE(identical(tdm::clamp(nan, 0.0f, 1.0f), nan));
    ASSERT_TRUE(identical(tdm::clamp(-nan, 0.0f, 1.0f), -nan));
    ASSERT_TRUE(identical(tdm::clamp(-2.0f, nan, 1.0f), -2.0f));
    ASSERT_TRUE(identical(tdm::clamp(2.0f, nan, 1.0f), 1.0f));
    ASSERT_TRUE(identical(tdm::clamp(2.0f, 0.0f, nan), 2.0f));
    ASSERT_TRUE(identical(tdm::clamp(-2.0f, 0.0f, nan), 0.0f));
}

TEST(ComputationsTest, ClampKeepsTheSignOfAZeroEqualToABound) {
    ASSERT_TRUE(identical(tdm::clamp(-0.0f, 0.0f, 1.0f), -0.0f));
    ASSERT_TRUE(identical(tdm::clamp(0.0f, -0.0f, 1.0f), 0.0f));
    ASSERT_TRUE(identical(tdm::clamp(0.0f, -1.0f, -0.0f), 0.0f));
    ASSERT_TRUE(identical(tdm::clamp(-0.0f, -1.0f, 0.0f), -0.0f));
    ASSERT_TRUE(identical(tdm::clamp(-1.0f, -0.0f, 1.0f), -0.0f));
    ASSERT_TRUE(identical(tdm::clamp(1.0f, -1.0f, -0.0f), -0.0f));
}

TEST(ComputationsTest, ClampYieldsHighWhereLowExceedsIt) {
    for (const float value : {-1.0f, 0.0f, 0.5f, 1.0f, 2.0f}) {
        ASSERT_TRUE(identical(tdm::clamp(value, 1.0f, 0.0f), 0.0f)) << value;
    }
    for (const int value : {-9, 0, 4, 9}) {
        ASSERT_EQ(tdm::clamp(value, 5, -3), -3) << value;
    }
}

namespace {

std::uint32_t bits_of(float value) {
    std::uint32_t bits;
    std::memcpy(&bits, &value, sizeof(bits));
    return bits;
}

bool same_bits(float a, float b) {
    return bits_of(a) == bits_of(b);
}

// The scalar fastasin as it stood before the generic form (TDM 7.1.1 Transforms.h), the bit reference.
float reference_fastasin(float value) {
    constexpr float FASTASIN_HALF_PI = static_cast<float>(1.5707963050);
    const bool nonnegative = (value >= 0.0f);
    value = std::abs(value);
    float omx = 1.0f - value;
    if (omx < 0.0f) {
        omx = 0.0f;
    }
    const float root = std::sqrt(omx);
    // clang-format off
    float result =
        ((((((-static_cast<float>(0.0012624911)
              * value + static_cast<float>(0.0066700901))
             * value - static_cast<float>(0.0170881256))
            * value + static_cast<float>(0.0308918810))
           * value - static_cast<float>(0.0501743046))
          * value + static_cast<float>(0.0889789874))
         * value - static_cast<float>(0.2145988016))
        * value + FASTASIN_HALF_PI;
    // clang-format on
    result *= root;
    return (nonnegative ? FASTASIN_HALF_PI - result : result - FASTASIN_HALF_PI);
}

std::vector<float> asin_arguments() {
    std::vector<float> values;
    for (int i = -160000; i <= 160000; ++i) {
        values.push_back(static_cast<float>(i) / 100000.0f);
    }
    const float specials[] = {-0.0f,
                              0.0f,
                              1.0f,
                              -1.0f,
                              1.0000001f,
                              -1.0000001f,
                              2.0f,
                              -2.0f,
                              1.0e6f,
                              -1.0e6f,
                              std::numeric_limits<float>::infinity(),
                              -std::numeric_limits<float>::infinity(),
                              std::numeric_limits<float>::quiet_NaN()};
    values.insert(values.end(), specials, specials + sizeof(specials) / sizeof(specials[0]));
    return values;
}

struct Pair {
    float y;
    float x;
};

std::vector<Pair> atan2_arguments() {
    std::vector<Pair> pairs;
    const float radii[] = {1.0e-4f, 0.25f, 1.0f, 3.0f, 1.0e4f};
    for (const float r : radii) {
        for (int k = 0; k < 4096; ++k) {
            const double angle = static_cast<double>(k) * (2.0 * 3.141592653589793 / 4096.0);
            pairs.push_back(Pair{static_cast<float>(r * std::sin(angle)), static_cast<float>(r * std::cos(angle))});
        }
    }
    return pairs;
}

const Pair signed_zero_rows[] = {
    {0.0f,  0.0f },
    {-0.0f, 0.0f },
    {0.0f,  -0.0f},
    {-0.0f, -0.0f},
    {0.0f,  1.0f },
    {-0.0f, 1.0f },
    {0.0f,  -1.0f},
    {-0.0f, -1.0f},
    {1.0f,  0.0f },
    {-1.0f, 0.0f },
    {1.0f,  -0.0f},
    {-1.0f, -0.0f},
    {0.0f,  2.5f },
    {-0.0f, -2.5f}
};

float dispatched_asin(float x) {
#if defined(TDM_ENABLE_FAST_ASIN)
    return tdm::fastasin(x);
#else
    return std::asin(x);
#endif
}

float dispatched_atan2(float y, float x) {
#if defined(TDM_ENABLE_FAST_ATAN2)
    return tdm::fastatan2(y, x);
#else
    return std::atan2(y, x);
#endif
}

}  // namespace

TEST(ComputationsTest, FastAsinIsTheScalarPolynomialToTheBit) {
    for (const float x : asin_arguments()) {
        ASSERT_TRUE(same_bits(tdm::fastasin(x), reference_fastasin(x))) << x;
    }
}

TEST(ComputationsTest, FastAtan2IsWithinItsBoundOfTheExactValue) {
    for (const Pair& p : atan2_arguments()) {
        const double exact = std::atan2(static_cast<double>(p.y), static_cast<double>(p.x));
        ASSERT_LE(std::abs(static_cast<double>(tdm::fastatan2(p.y, p.x)) - exact), 4.0e-7) << p.y << ", " << p.x;
    }
}

TEST(ComputationsTest, FastAtan2TakesTheLibmSignsOfZero) {
    for (const Pair& p : signed_zero_rows) {
        ASSERT_TRUE(same_bits(tdm::fastatan2(p.y, p.x), std::atan2(p.y, p.x))) << p.y << ", " << p.x;
    }
}

// The dispatch the conversions take, in the state this build selects.
TEST(ComputationsTest, AsinAndAtan2DispatchByTheirKnobs) {
    for (const float x : asin_arguments()) {
        ASSERT_TRUE(same_bits(tdm::impl::asin(x), dispatched_asin(x))) << x;
    }
    for (const Pair& p : atan2_arguments()) {
        ASSERT_TRUE(same_bits(tdm::impl::atan2(p.y, p.x), dispatched_atan2(p.y, p.x))) << p.y << ", " << p.x;
    }
}

// The xyz extraction's and the twist angle's arithmetic written out over the libm functions (the polynomials under
// the knobs), against the library: the conversions' bits are the dispatch's.
TEST(ComputationsTest, QuaternionToEulerAndTwistAngleTakeTheDispatchedFunctions) {
    const tdm::rot_sign positive{tdm::rot_dir::positive, tdm::rot_dir::positive, tdm::rot_dir::positive};
    const float raw[][4] = {
        {0.1f,  0.2f,  0.3f,  0.9f },
        {-0.4f, 0.1f,  0.7f,  0.5f },
        {0.0f,  0.0f,  0.0f,  1.0f },
        {0.7f,  0.0f,  0.0f,  0.7f },
        {0.3f,  -0.6f, 0.2f,  -0.7f},
        {0.5f,  0.5f,  -0.5f, 0.5f }
    };
    for (const auto& r : raw) {
        const tdm::fquat q = tdm::normalize(tdm::fquat{r[0], r[1], r[2], r[3]});
        const float x2 = q.x + q.x;
        const float y2 = q.y + q.y;
        const float z2 = q.z + q.z;
        const float xx2 = q.x * x2;
        const float xy2 = q.x * y2;
        const float xz2 = q.x * z2;
        const float yy2 = q.y * y2;
        const float yz2 = q.y * z2;
        const float zz2 = q.z * z2;
        const float wx2 = q.w * x2;
        const float wy2 = q.w * y2;
        const float wz2 = q.w * z2;
        const float sy = xz2 - wy2;
        const bool in_range = std::abs(sy) < 1.0f - 8.0f * std::numeric_limits<float>::epsilon();
        const float half_pi = 0.5f * static_cast<float>(tdm::pi());
        const float angle_x =
            dispatched_atan2(in_range ? yz2 + wx2 : wx2 - yz2, in_range ? 1.0f - (xx2 + yy2) : 1.0f - (xx2 + zz2));
        const float angle_y = in_range ? dispatched_asin(-sy) : (sy < 0.0f ? half_pi : -half_pi);
        const float angle_z = dispatched_atan2(in_range ? xy2 + wz2 : 0.0f, in_range ? 1.0f - (yy2 + zz2) : 1.0f);
        const tdm::frad3 euler = q.euler(tdm::rot_seq::xyz, positive);
        ASSERT_TRUE(same_bits(euler[0].value, angle_x)) << r[0];
        ASSERT_TRUE(same_bits(euler[1].value, angle_y)) << r[0];
        ASSERT_TRUE(same_bits(euler[2].value, angle_z)) << r[0];
        const float theta = 2.0f * dispatched_atan2(q.x, q.w);
        const float wrapped = (theta > 3.1415927f) ? theta - 6.2831855f : ((theta <= -3.1415927f) ? theta + 6.2831855f : theta);
        ASSERT_TRUE(same_bits(tdm::twist_angle(q, 0u).value, (q.x == 0.0f && q.w == 0.0f) ? 0.0f : wrapped)) << r[0];
    }
}

// slerp's linear arm begins an epsilon under a unit cosine: at the threshold the trigonometric arm runs over a sine
// of root two epsilon, one ulp over the linear arm, each finite and within the arcs' own difference of the lerp; the
// antipode takes the flip and the linear arm back to the first rotation.
TEST(ComputationsTest, SlerpArmsMeetAnEpsilonUnderAUnitCosine) {
    const float eps = std::numeric_limits<float>::epsilon();
    const tdm::fquat a{0.0f, 0.0f, 0.0f, 1.0f};
    const float trigonometric = 1.0f - eps;
    const float linear = std::nextafter(trigonometric, 1.0f);
    for (const float w : {trigonometric, linear}) {
        const float s = std::sqrt(1.0f - w * w);
        const tdm::fquat b{s, 0.0f, 0.0f, w};
        ASSERT_EQ(tdm::dot(a, b), w);
        for (const float t : {0.0f, 0.25f, 0.5f, 0.75f, 1.0f}) {
            const tdm::fquat slerped = tdm::slerp(a, b, t);
            const tdm::fquat lerped = tdm::lerp(a, b, t);
            ASSERT_TRUE(std::isfinite(slerped.x) && std::isfinite(slerped.w)) << w << " " << t;
            ASSERT_NEAR(slerped.x, lerped.x, 8.0f * eps) << w << " " << t;
            ASSERT_EQ(slerped.y, 0.0f);
            ASSERT_EQ(slerped.z, 0.0f);
            ASSERT_NEAR(slerped.w, lerped.w, 8.0f * eps) << w << " " << t;
            ASSERT_NEAR(slerped.length(), 1.0f, 8.0f * eps) << w << " " << t;
        }
    }
    for (const float t : {0.0f, 0.25f, 0.5f, 0.75f, 1.0f}) {
        const tdm::fquat back = tdm::slerp(a, -a, t);
        ASSERT_EQ(back.x, 0.0f);
        ASSERT_EQ(back.w, 1.0f) << t;
    }
}

namespace {

bool same_quat_bits(const tdm::fquat& a, const tdm::fquat& b) {
    return same_bits(a.x, b.x) && same_bits(a.y, b.y) && same_bits(a.z, b.z) && same_bits(a.w, b.w);
}

bool same_vec_bits(const tdm::fvec4& a, const tdm::fvec4& b) {
    return same_bits(a[0], b[0]) && same_bits(a[1], b[1]) && same_bits(a[2], b[2]) && same_bits(a[3], b[3]);
}

bool all_nan(const tdm::fquat& q) {
    return std::isnan(q.x) && std::isnan(q.y) && std::isnan(q.z) && std::isnan(q.w);
}

bool all_nan(const tdm::fvec4& v) {
    return std::isnan(v[0]) && std::isnan(v[1]) && std::isnan(v[2]) && std::isnan(v[3]);
}

tdm::fvec4 components_of(const tdm::fquat& q) {
    return tdm::fvec4{q.x, q.y, q.z, q.w};
}

}  // namespace

TEST(ComputationsTest, SelectBlendsAVectorAndAQuaternionByTheMask) {
    const tdm::fvec3 a{1.0f, -2.0f, 3.0f};
    const tdm::fvec3 b{-4.0f, 5.0f, -6.0f};
    ASSERT_EQ(tdm::select(true, a, b), a);
    ASSERT_EQ(tdm::select(false, a, b), b);
    const tdm::fquat p{0.1f, 0.2f, 0.3f, 0.4f};
    const tdm::fquat q{-0.5f, -0.6f, -0.7f, 0.8f};
    ASSERT_EQ(tdm::select(true, p, q), p);
    ASSERT_EQ(tdm::select(false, p, q), q);
}

// From 0.4 radians about y to the far-hemisphere spelling of 2 radians: the given arc's midpoint reads 1.2 - pi, the
// long way round, where the shorter arc's reads 1.2, and its end is b itself where the shorter arc ends at -b. An
// acute pair interpolates to one point under either policy within 16 epsilon, the two policies' weights each a sine
// over a sine a few ulps wide and their angles read two ways, from the acos of the dot and the chord's arcsine; the
// antipode takes the linear arm's bits under both, and a pair one ulp short of the flip walks a finite near-half
// circle.
TEST(ComputationsTest, SlerpAlongTheGivenArcWalksTheLongWayRoundAnObtusePair) {
    const float pi = static_cast<float>(tdm::pi());
    const float eps = std::numeric_limits<float>::epsilon();
    const tdm::fquat a = tdm::rotation_about(1u, tdm::frad{0.4f});
    const tdm::fquat b = tdm::negate(tdm::rotation_about(1u, tdm::frad{2.0f}));
    ASSERT_LT(tdm::dot(a, b), 0.0f);
    const tdm::fquat shorter = tdm::slerp(a, b, 0.5f);
    const tdm::fquat given = tdm::slerp<tdm::arc_policy::given>(a, b, 0.5f);
    ASSERT_NEAR(tdm::twist_angle(shorter, 1u).value, 1.2f, 1e-6f);
    ASSERT_NEAR(tdm::twist_angle(given, 1u).value, 1.2f - pi, 1e-6f);
    ASSERT_NEAR(given.length(), 1.0f, 1e-6f);
    const tdm::fquat start = tdm::slerp<tdm::arc_policy::given>(a, b, 0.0f);
    const tdm::fquat end = tdm::slerp<tdm::arc_policy::given>(a, b, 1.0f);
    const tdm::fquat shorterEnd = tdm::slerp(a, b, 1.0f);
    ASSERT_NEAR(start.y, a.y, 1e-6f);
    ASSERT_NEAR(start.w, a.w, 1e-6f);
    ASSERT_NEAR(end.y, b.y, 1e-6f);
    ASSERT_NEAR(end.w, b.w, 1e-6f);
    ASSERT_NEAR(shorterEnd.y, -b.y, 1e-6f);
    ASSERT_NEAR(shorterEnd.w, -b.w, 1e-6f);
    for (const float t : {0.0f, 0.25f, 0.5f, 0.75f, 1.0f}) {
        ASSERT_TRUE(same_quat_bits(tdm::slerp<tdm::arc_policy::shorter>(a, b, t), tdm::slerp(a, b, t))) << t;
        ASSERT_NEAR(tdm::length(tdm::slerp<tdm::arc_policy::given>(a, -b, t) - tdm::slerp(a, -b, t)), 0.0f, 16.0f * eps) << t;
        const tdm::fquat identity{};
        ASSERT_TRUE(
            same_quat_bits(tdm::slerp<tdm::arc_policy::given>(identity, -identity, t), tdm::slerp(identity, -identity, t)))
            << t;
        ASSERT_EQ(tdm::slerp<tdm::arc_policy::given>(identity, -identity, t).w, 1.0f) << t;
    }
    // Unit records at the cut and one, two and six ulps of w outside it, every component rounded from its unit
    // value: the trigonometric arm's midpoint is unit within the arm's conditioning, an ulp of a weight the reciprocal
    // of the chord in size.
    const float w = 1.0f - eps;
    for (const int ulps : {0, 1, 2, 6}) {
        float outside = w;
        for (int i = 0; i < ulps; ++i) {
            outside = std::nextafter(outside, 0.0f);
        }
        const tdm::fquat nearAntipode{std::sqrt(1.0f - outside * outside), 0.0f, 0.0f, -outside};
        ASSERT_EQ(tdm::dot(tdm::fquat{}, nearAntipode), -outside);
        const tdm::fquat mid = tdm::slerp<tdm::arc_policy::given>(tdm::fquat{}, nearAntipode, 0.5f);
        ASSERT_TRUE(std::isfinite(mid.x) && std::isfinite(mid.w)) << ulps;
        ASSERT_NEAR(mid.length(), 1.0f, 1e-3f) << ulps;
        ASSERT_NEAR(mid.x, 1.0f, 1e-3f) << ulps;
        ASSERT_NEAR(mid.w, 0.0f, 1e-3f) << ulps;
    }
    const float past = std::nextafter(w, 1.0f);
    const tdm::fquat antipode{std::sqrt(1.0f - past * past), 0.0f, 0.0f, -past};
    const tdm::fquat flipped = tdm::slerp<tdm::arc_policy::given>(tdm::fquat{}, antipode, 0.5f);
    ASSERT_GT(flipped.w, 0.99f);
}

// normalize with a fallback over unit, scaled, large, subnormal and non-finite records is normalize to the bit
// wherever the squared length is not zero - a subnormal square and an overflowed one included - and the fallback's
// bits where it is: the zero quaternion in either sign of zero and a record whose squares all underflow.
TEST(ComputationsTest, NormalizeWithAFallbackIsNormalizeWhereTheSquaredLengthIsNotZeroAndTheFallbackWhereItIs) {
    const float infinity = std::numeric_limits<float>::infinity();
    const float nan = std::numeric_limits<float>::quiet_NaN();
    const tdm::fquat fallback{0.1f, -0.5f, 0.7f, 0.5f};
    const tdm::fquat kept[] = {
        tdm::fquat{0.0f,     0.0f,    0.0f,   1.0f  },
        tdm::fquat{0.1f,     0.2f,    0.3f,   -0.5f },
        tdm::fquat{-3.0f,    4.0f,    12.0f,  84.0f },
        tdm::fquat{1e18f,    -2e18f,  3e18f,  1e17f },
        tdm::fquat{3e38f,    -3e38f,  3e38f,  3e38f },
        tdm::fquat{1e-20f,   -2e-20f, 0.0f,   3e-20f},
        tdm::fquat{0.0f,     0.0f,    4e-23f, 0.0f  },
        tdm::fquat{infinity, 0.0f,    0.0f,   1.0f  },
        tdm::fquat{nan,      0.5f,    0.0f,   0.5f  }
    };
    for (const tdm::fquat& q : kept) {
        ASSERT_NE(q.length2(), 0.0f) << q.x;
        const tdm::fvec4 unit = components_of(tdm::normalize(q));
        const tdm::fvec4 guarded = components_of(tdm::normalize(q, fallback));
        const tdm::fvec4 named = components_of(tdm::normalize<tdm::scale_policy::normal>(q, fallback));
        for (tdm::dim_t i = 0u; i < 4u; ++i) {
            ASSERT_TRUE(same_bits(guarded[i], unit[i]) || (std::isnan(guarded[i]) && std::isnan(unit[i]))) << q.x << " " << i;
            ASSERT_TRUE(same_bits(named[i], unit[i]) || (std::isnan(named[i]) && std::isnan(unit[i]))) << q.x << " " << i;
        }
    }
    ASSERT_LT(tdm::fquat(0.0f, 0.0f, 4e-23f, 0.0f).length2(), std::numeric_limits<float>::min());
    const tdm::fquat vanished[] = {
        tdm::fquat{0.0f,   0.0f,    0.0f,   0.0f  },
        tdm::fquat{-0.0f,  0.0f,    -0.0f,  -0.0f },
        tdm::fquat{1e-23f, -1e-23f, 1e-23f, 1e-23f},
        tdm::fquat{1e-40f, 0.0f,    2e-40f, 0.0f  }
    };
    for (const tdm::fquat& q : vanished) {
        ASSERT_EQ(q.length2(), 0.0f) << q.x;
        ASSERT_TRUE(same_quat_bits(tdm::normalize(q, fallback), fallback)) << q.x;
        ASSERT_TRUE(same_quat_bits(tdm::normalize(q, tdm::fquat{}), tdm::fquat{})) << q.x;
    }
    const tdm::quat<double> wide{1e-200, 0.0, 0.0, 0.0};
    const tdm::quat<double> wide_fallback{0.0, 0.0, 0.0, 1.0};
    ASSERT_EQ(tdm::normalize(wide, wide_fallback), wide_fallback);
    ASSERT_EQ(tdm::normalize(tdm::quat<double>{0.0, 3.0, 0.0, 4.0}, wide_fallback),
              tdm::normalize(tdm::quat<double>{0.0, 3.0, 0.0, 4.0}));
}

namespace {

// The point at fraction t of the arc from a to b as the two are given, built without slerp: a turned toward the unit
// part of b normal to it by t of the angle atan2 reads from that part's length and the dot.
tdm::quat<double> point_along_given_arc(const tdm::quat<double>& a, const tdm::quat<double>& b, double t) {
    const double cosine = tdm::dot(a, b);
    const tdm::quat<double> normal = b - a * cosine;
    const double sine = normal.length();
    const double angle = t * std::atan2(sine, cosine);
    return a * std::cos(angle) + normal * (std::sin(angle) / sine);
}

}  // namespace

// An obtuse unit pair along the shorter arc: the float interpolation and the double one over the same records are
// the point at that fraction of the arc to the second record negated, and unit.
TEST(ComputationsTest, SlerpAlongTheShorterArcOfAnObtuseUnitPairIsThePointOnTheArcToTheAntipode) {
    const tdm::fquat q1 = tdm::normalize(tdm::fquat{0.1f, 0.2f, 0.3f, -0.5f});
    const tdm::fquat q2 = tdm::normalize(tdm::fquat{-0.1f, -0.2f, -0.3f, 0.25f});
    ASSERT_LT(tdm::dot(q1, q2), 0.0f);
    const tdm::quat<double> wide1{q1.x, q1.y, q1.z, q1.w};
    const tdm::quat<double> wide2{q2.x, q2.y, q2.z, q2.w};
    const tdm::quat<double> expected = point_along_given_arc(wide1, -wide2, 0.4);
    const tdm::fquat narrow = tdm::slerp(q1, q2, 0.4f);
    const tdm::quat<double> wide = tdm::slerp(wide1, wide2, 0.4);
    ASSERT_NEAR(narrow.x, static_cast<float>(expected.x), 1e-6f);
    ASSERT_NEAR(narrow.y, static_cast<float>(expected.y), 1e-6f);
    ASSERT_NEAR(narrow.z, static_cast<float>(expected.z), 1e-6f);
    ASSERT_NEAR(narrow.w, static_cast<float>(expected.w), 1e-6f);
    ASSERT_NEAR(narrow.length(), 1.0f, 1e-6f);
    ASSERT_NEAR(wide.x, expected.x, 1e-7);
    ASSERT_NEAR(wide.y, expected.y, 1e-7);
    ASSERT_NEAR(wide.z, expected.z, 1e-7);
    ASSERT_NEAR(wide.w, expected.w, 1e-7);
}

// The given arc at its antipodal cut: unit pairs, each component rounded from its unit value, whose float dot rounds
// exactly onto -(1 - eps), one ulp inside the flip. The float interpolation is within 1e-3 of the point at that
// fraction of the given arc and unit to 1e-3 along it, where the acos of that dot reads an angle that leaves the first
// pair's midpoint 1.024 long. The bound is the two weights' own: each is the reciprocal of the chord, 2048, in size,
// so its ulp alone is 2.4e-4 of the result, and the angle's, pi less the chord's in float, 1.8e-4 of the second
// pair's midpoint. The ends are the records to two epsilon. The double interpolation is the point to 1e-4 only: the
// record's 2e-8 of length, magnified by the reciprocal of the chord.
TEST(ComputationsTest, SlerpAlongTheGivenArcIsUnitAtItsAntipodalCut) {
    const float eps = std::numeric_limits<float>::epsilon();
    const tdm::fquat firsts[] = {
        tdm::fquat{0.5f, 0.5f, 0.5f, 0.5f},
        tdm::fquat{0.0f, 0.0f, 0.0f, 1.0f}
    };
    const tdm::fquat seconds[] = {
        tdm::fquat{-0.4996463954f, -0.5003535151f, -0.4999999404f, -0.4999999404f      },
        tdm::fquat{0.00048828125f, 0.0f,           0.0f,           -0.9999998807907104f}
    };
    for (std::size_t pair = 0u; pair < 2u; ++pair) {
        const tdm::fquat q1 = firsts[pair];
        const tdm::fquat q2 = seconds[pair];
        ASSERT_EQ(tdm::dot(q1, q2), -(1.0f - eps)) << pair;
        ASSERT_EQ(q2.length(), 1.0f) << pair;
        const tdm::quat<double> wide1{q1.x, q1.y, q1.z, q1.w};
        const tdm::quat<double> wide2{q2.x, q2.y, q2.z, q2.w};
        for (const float t : {0.25f, 0.5f, 0.75f}) {
            const tdm::fquat narrow = tdm::slerp<tdm::arc_policy::given>(q1, q2, t);
            const tdm::quat<double> wide = tdm::slerp<tdm::arc_policy::given>(wide1, wide2, static_cast<double>(t));
            const tdm::quat<double> expected = point_along_given_arc(wide1, wide2, static_cast<double>(t));
            ASSERT_NEAR(narrow.length(), 1.0f, 1e-3f) << pair << " " << t;
            ASSERT_NEAR(narrow.x, static_cast<float>(expected.x), 1e-3f) << pair << " " << t;
            ASSERT_NEAR(narrow.y, static_cast<float>(expected.y), 1e-3f) << pair << " " << t;
            ASSERT_NEAR(narrow.z, static_cast<float>(expected.z), 1e-3f) << pair << " " << t;
            ASSERT_NEAR(narrow.w, static_cast<float>(expected.w), 1e-3f) << pair << " " << t;
            ASSERT_NEAR(wide.x, expected.x, 1e-4) << pair << " " << t;
            ASSERT_NEAR(wide.y, expected.y, 1e-4) << pair << " " << t;
            ASSERT_NEAR(wide.z, expected.z, 1e-4) << pair << " " << t;
            ASSERT_NEAR(wide.w, expected.w, 1e-4) << pair << " " << t;
            ASSERT_NEAR(tdm::slerp(q1, q2, t).length(), 1.0f, 1e-6f) << pair << " " << t;
        }
        const tdm::fquat start = tdm::slerp<tdm::arc_policy::given>(q1, q2, 0.0f);
        const tdm::fquat end = tdm::slerp<tdm::arc_policy::given>(q1, q2, 1.0f);
        ASSERT_NEAR(tdm::length(start - q1), 0.0f, 2.0f * eps) << pair;
        ASSERT_NEAR(tdm::length(end - q2), 0.0f, 2.0f * eps) << pair;
    }
}

// A pair coincident to within its rounding, with q2 or with its antipode, has a squared chord under epsilon whatever
// its dot rounds to: the record's own dot rounds an epsilon short of one, under the linear arm's threshold and on the
// given arc's cut, where the chord's angle is zero, or pi less it float pi, and its sine no divisor. Along the given
// arc the record against itself or its antipode is the linear arm's to the bit, the record, and against its antipode
// moved by 1e-8 the linear arm's unit quaternion beside the record. The shorter arc reads root two epsilon from the
// acos of that dot, so it runs the trigonometric arm over the same pairs and is the linear arm's within eight
// epsilon, that arm's rounding, not to the bit.
TEST(ComputationsTest, SlerpAlongTheGivenArcOfACoincidentPairIsTheLinearArmsWhateverItsDotRoundsTo) {
    const float eps = std::numeric_limits<float>::epsilon();
    const tdm::fquat q{-0.7810384631156921f, 0.5333625674247742f, -0.25323352217674255f, -0.20341093838214874f};
    ASSERT_EQ(tdm::dot(q, q), 1.0f - eps);
    const tdm::fquat first{0.0f, 0.0486792400f, 0.6815093160f, 0.7301885486f};
    const tdm::fquat beside{1e-8f, -0.0486792400f, -0.6815093160f, -0.7301885486f};
    ASSERT_EQ(tdm::dot(first, beside), -(1.0f - eps));
    for (const float t : {0.0f, 0.25f, 0.5f, 0.75f, 1.0f}) {
        const tdm::fquat lerped = tdm::lerp(q, q, t);
        ASSERT_NEAR(lerped.x, q.x, eps) << t;
        ASSERT_NEAR(lerped.w, q.w, eps) << t;
        ASSERT_TRUE(same_quat_bits(tdm::slerp<tdm::arc_policy::given>(q, q, t), lerped)) << t;
        ASSERT_TRUE(same_quat_bits(tdm::slerp<tdm::arc_policy::given>(q, -q, t), lerped)) << t;
        ASSERT_NEAR(tdm::length(tdm::slerp(q, q, t) - lerped), 0.0f, 8.0f * eps) << t;
        ASSERT_NEAR(tdm::length(tdm::slerp(q, -q, t) - lerped), 0.0f, 8.0f * eps) << t;
        const tdm::fquat flipped = tdm::slerp<tdm::arc_policy::given>(first, beside, t);
        ASSERT_TRUE(same_quat_bits(flipped, tdm::lerp(first, -beside, t))) << t;
        ASSERT_NEAR(tdm::length(flipped - first), 0.0f, 1e-7f) << t;
        ASSERT_TRUE(same_quat_bits(tdm::slerp<tdm::arc_policy::given>(first, -beside, t), flipped)) << t;
        ASSERT_NEAR(tdm::length(tdm::slerp(first, beside, t) - flipped), 0.0f, 8.0f * eps) << t;
    }
}

namespace {

// The division by the length spelled out: the bit reference of normalize, and of normalize<scale_policy::any>
// wherever the squared length is a normal float.
tdm::fvec4 division_by_length(tdm::fvec4 v) {
    const float l = std::sqrt((v * v).sum());
    for (tdm::dim_t i = {}; i < 4u; ++i) {
        v[i] /= l;
    }
    return v;
}

tdm::fquat division_by_length(tdm::fquat q) {
    const float il = 1.0f / std::sqrt(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w);
    q.x *= il;
    q.y *= il;
    q.z *= il;
    q.w *= il;
    return q;
}

}  // namespace

namespace {

// A value in [-1, 1) from the engine's own bits: the engine's sequence is specified, a distribution's is not, so the
// records below are the same on every platform.
float signed_unit_from(std::mt19937& generator) {
    return static_cast<float>(generator() >> 8u) * (2.0f / 16777216.0f) - 1.0f;
}

// A scale read through a volatile, so every scaled record is a runtime operand and no compiler folds its squared
// length at compile time (MSVC reports the overflow of such a fold at the element's ceiling as a warning).
float unfolded(float value) {
    volatile float opaque = value;
    return opaque;
}

float largest_magnitude_of(const tdm::fquat& q) {
    return std::max(std::max(std::fabs(q.x), std::fabs(q.y)), std::max(std::fabs(q.z), std::fabs(q.w)));
}

// The shorter arc with its angle the acos of the dot, spelled out: the bit reference of slerp under the default
// policy.
tdm::fquat slerp_by_the_acos_of_the_dot(const tdm::fquat& q1, const tdm::fquat& q2, float t) {
    const float dotted = tdm::dot(q1, q2);
    const bool flipped = dotted < 0.0f;
    const float costheta = flipped ? -dotted : dotted;
    const tdm::fquat end = flipped ? -q2 : q2;
    if (costheta > (1.0f - std::numeric_limits<float>::epsilon())) {
        return q1 * (1.0f - t) + end * t;
    }
    const float theta = std::acos(costheta);
    const float rsintheta = 1.0f / std::sin(theta);
    return q1 * (std::sin((1.0f - t) * theta) * rsintheta) + end * (std::sin(t * theta) * rsintheta);
}

// The given arc with its angle twice the arcsine of half the chord to the nearer of q2 and its antipode, spelled out
// with the arcsine the build takes: the bit reference of slerp under the given policy.
tdm::fquat slerp_by_the_arcsine_of_the_chord(const tdm::fquat& q1, const tdm::fquat& q2, float t) {
    const float eps = std::numeric_limits<float>::epsilon();
    const float half_pi = static_cast<float>(0.5 * tdm::pi());
    const float dotted = tdm::dot(q1, q2);
    const float nearer = (dotted < 0.0f) ? -1.0f : 1.0f;
    const float chord2 = (q1 - q2 * nearer).length2();
    const float unflipped = (chord2 < eps) ? nearer : dotted;
    const float flip = (unflipped < -(1.0f - eps)) ? -1.0f : 1.0f;
    const float costheta = unflipped * flip;
    if (costheta > (1.0f - eps)) {
        return q1 * (1.0f - t) + q2 * flip * t;
    }
    const float half_chord = std::sqrt(chord2) * 0.5f;
    const float half_angle = dispatched_asin((half_chord > 1.0f) ? 1.0f : half_chord);
    const float half_theta = (costheta < 0.0f) ? (half_pi - half_angle) : half_angle;
    const float theta = half_theta + half_theta;
    const float rsintheta = 1.0f / std::sin(theta);
    return q1 * (std::sin((1.0f - t) * theta) * rsintheta) + q2 * flip * (std::sin(t * theta) * rsintheta);
}

}  // namespace

// The shorter arc, the default policy, is the acos form to the bit over every pair - records of any length, unit
// pairs, a unit pair a few root epsilon apart and its antipodal twin, a record against itself and its antipode - where
// the given arc reads the chord. The records are the engine's, runtime operands on both sides, so no compiler folds
// one side's acos or sine and calls the other's.
TEST(ComputationsTest, SlerpAlongTheShorterArcIsTheAcosOfTheDotsToTheBit) {
    const float fractions[] = {0.0f, 0.25f, 0.4f, 0.5f, 0.75f, 1.0f};
    std::mt19937 generator{67u};
    for (int n = 0; n < 2000; ++n) {
        const tdm::fquat a{signed_unit_from(generator),
                           signed_unit_from(generator),
                           signed_unit_from(generator),
                           signed_unit_from(generator)};
        const tdm::fquat b{signed_unit_from(generator),
                           signed_unit_from(generator),
                           signed_unit_from(generator),
                           signed_unit_from(generator)};
        if (a.length2() < 1e-6f || b.length2() < 1e-6f) {
            continue;
        }
        const tdm::fquat first = tdm::normalize(a);
        const tdm::fquat beside = tdm::normalize(first + b * 2e-3f);
        const tdm::fquat firsts[] = {a, first, first, first, first, first};
        const tdm::fquat seconds[] = {b, tdm::normalize(b), beside, -beside, first, -first};
        for (std::size_t pair = 0u; pair < 6u; ++pair) {
            for (const float t : fractions) {
                const tdm::fquat reference = slerp_by_the_acos_of_the_dot(firsts[pair], seconds[pair], t);
                ASSERT_TRUE(same_quat_bits(tdm::slerp(firsts[pair], seconds[pair], t), reference))
                    << n << " " << pair << " " << t;
                ASSERT_TRUE(same_quat_bits(tdm::slerp<tdm::arc_policy::shorter>(firsts[pair], seconds[pair], t), reference))
                    << n << " " << pair << " " << t;
            }
        }
    }
}

// The given arc is the chord form to the bit over the same pairs, its arcsine the element's or, under
// TDM_ENABLE_FAST_ASIN, the polynomial.
TEST(ComputationsTest, SlerpAlongTheGivenArcIsTheArcsineOfTheChordsToTheBit) {
    const float fractions[] = {0.0f, 0.25f, 0.4f, 0.5f, 0.75f, 1.0f};
    std::mt19937 generator{67u};
    for (int n = 0; n < 2000; ++n) {
        const tdm::fquat a{signed_unit_from(generator),
                           signed_unit_from(generator),
                           signed_unit_from(generator),
                           signed_unit_from(generator)};
        const tdm::fquat b{signed_unit_from(generator),
                           signed_unit_from(generator),
                           signed_unit_from(generator),
                           signed_unit_from(generator)};
        if (a.length2() < 1e-6f || b.length2() < 1e-6f) {
            continue;
        }
        const tdm::fquat first = tdm::normalize(a);
        const tdm::fquat beside = tdm::normalize(first + b * 2e-3f);
        const tdm::fquat seconds[] = {tdm::normalize(b), beside, -beside, first, -first};
        for (std::size_t pair = 0u; pair < 5u; ++pair) {
            for (const float t : fractions) {
                const tdm::fquat reference = slerp_by_the_arcsine_of_the_chord(first, seconds[pair], t);
                ASSERT_TRUE(same_quat_bits(tdm::slerp<tdm::arc_policy::given>(first, seconds[pair], t), reference))
                    << n << " " << pair << " " << t;
            }
        }
    }
}

// The given arc from 5e-4 to 1e-2 off its antipodal cut, over the engine's unit pairs: the interpolation is unit
// within the bound of the arcsine the build takes - the element's, or the polynomial under TDM_ENABLE_FAST_ASIN -
// where the acos of the dot leaves it 0.72 off. A pair the arc flips or takes for coincident is the linear arm's.
TEST(ComputationsTest, SlerpAlongTheGivenArcIsUnitNearItsAntipodalCutUnderEitherArcsine) {
#if defined(TDM_ENABLE_FAST_ASIN)
    const float bound = 1.25e-3f;
#else
    const float bound = 1e-3f;
#endif
    const float eps = std::numeric_limits<float>::epsilon();
    const float offsets[] = {5e-4f, 1e-3f, 2e-3f, 5e-3f, 1e-2f};
    std::mt19937 generator{89u};
    std::size_t pairs = 0ul;
    for (int n = 0; n < 20000; ++n) {
        const tdm::fquat a{signed_unit_from(generator),
                           signed_unit_from(generator),
                           signed_unit_from(generator),
                           signed_unit_from(generator)};
        const tdm::fquat b{signed_unit_from(generator),
                           signed_unit_from(generator),
                           signed_unit_from(generator),
                           signed_unit_from(generator)};
        if (a.length2() < 1e-3f) {
            continue;
        }
        const tdm::fquat first = tdm::normalize(a);
        for (const float offset : offsets) {
            const tdm::fquat second = -tdm::normalize(first + b * offset);
            if ((tdm::dot(first, second) < -(1.0f - eps)) || ((first + second).length2() < eps)) {
                continue;
            }
            ++pairs;
            for (const float t : {0.25f, 0.5f, 0.75f}) {
                ASSERT_NEAR(tdm::slerp<tdm::arc_policy::given>(first, second, t).length(), 1.0f, bound)
                    << n << " " << offset << " " << t;
            }
        }
    }
    ASSERT_GT(pairs, 80000ul);
}

// The given arc's obtuse angle, twice half pi less half the chord's angle, is pi less the chord's angle to the
// bit in float and in double: doubling is exact, so it commutes with the rounding of the difference. The half angles
// are an arcsine's range, its ends and their neighbourhoods included.
TEST(ComputationsTest, TwiceHalfPiLessAHalfAngleIsPiLessTheAngleToTheBit) {
    const float half_pi = static_cast<float>(0.5 * tdm::pi());
    const float pi = static_cast<float>(tdm::pi());
    const double wide_half_pi = 0.5 * tdm::pi();
    const double wide_pi = tdm::pi();
    ASSERT_EQ(half_pi + half_pi, pi);
    std::mt19937 generator{73u};
    for (int n = 0; n < 200000; ++n) {
        const float unit = 0.5f * (signed_unit_from(generator) + 1.0f);
        for (const float h : {unit * half_pi, half_pi - unit * 1e-3f, unit * 1e-6f, std::asin(unit), 0.0f, half_pi}) {
            const float half_theta = half_pi - h;
            ASSERT_EQ(half_theta + half_theta, pi - (h + h)) << h;
            const double wide_h = static_cast<double>(h) * (1.0 - 1e-9 * static_cast<double>(unit));
            const double wide_half_theta = wide_half_pi - wide_h;
            ASSERT_EQ(wide_half_theta + wide_half_theta, wide_pi - (wide_h + wide_h)) << wide_h;
        }
    }
}

TEST(ComputationsTest, NormalizeIsTheDivisionByTheLengthAndAnyScaleAgreesWhereThatIsNormal) {
    std::mt19937 generator{58u};
    const float scales[] = {1.0f, 4.0f, 1e-3f, 1e3f, 1e-15f, 1e15f, std::ldexp(1.0f, -60), std::ldexp(1.0f, 60)};
    std::size_t records = 0ul;
    for (int n = 0; n < 4000; ++n) {
        const tdm::fquat q{signed_unit_from(generator),
                           signed_unit_from(generator),
                           signed_unit_from(generator),
                           signed_unit_from(generator)};
        for (const float scale : scales) {
            const tdm::fquat record = q * scale;
            const float l2 = record.length2();
            if (!(l2 >= std::numeric_limits<float>::min() && l2 <= std::numeric_limits<float>::max())) {
                continue;
            }
            ++records;
            ASSERT_TRUE(same_quat_bits(tdm::normalize(record), division_by_length(record))) << n << " " << scale;
            ASSERT_TRUE(same_vec_bits(tdm::normalize(components_of(record)), division_by_length(components_of(record))))
                << n << " " << scale;
            ASSERT_TRUE(same_quat_bits(tdm::normalize<tdm::scale_policy::any>(record), tdm::normalize(record)))
                << n << " " << scale;
            ASSERT_TRUE(same_vec_bits(tdm::normalize<tdm::scale_policy::any>(components_of(record)),
                                      tdm::normalize(components_of(record))))
                << n << " " << scale;
        }
    }
    ASSERT_GT(records, 30000ul);
    // Both ends of `any`'s normal range, on records whose squared length is exactly the smallest normal number and
    // exactly the largest finite one and on which the plain bits and the unit-range twin's disagree: the plain bits,
    // so both thresholds are pinned inclusive; under the lower one the largest-component arm, unit.
    const tdm::fquat atEnds[] = {
        tdm::fquat{std::ldexp(-17008548.0f, -88),
                   std::ldexp(-18111024.0f, -89),
                   std::ldexp(-31378792.0f, -89),
                   std::ldexp(-22548828.0f, -88)},
        tdm::fquat{1.3043818e19f, 1.3043818e19f, 0.0f, 0.0f}
    };
    ASSERT_EQ(atEnds[0].length2(), std::numeric_limits<float>::min());
    ASSERT_EQ(atEnds[1].length2(), std::numeric_limits<float>::max());
    for (const tdm::fquat& record : atEnds) {
        const tdm::fquat plain = tdm::normalize(record);
        ASSERT_FALSE(same_quat_bits(plain, tdm::normalize(record / largest_magnitude_of(record))));
        ASSERT_TRUE(same_quat_bits(tdm::normalize<tdm::scale_policy::any>(record), plain));
    }
    const float edge = std::sqrt(std::numeric_limits<float>::min());
    const tdm::fquat underEdge{0.6f * std::nextafter(edge, 0.0f), 0.0f, 0.8f * std::nextafter(edge, 0.0f), 0.0f};
    ASSERT_LT(underEdge.length2(), std::numeric_limits<float>::min());
    const tdm::fquat rescued = tdm::normalize<tdm::scale_policy::any>(underEdge);
    ASSERT_NEAR(rescued.x, 0.6f, 1e-6f);
    ASSERT_NEAR(rescued.z, 0.8f, 1e-6f);
    ASSERT_NEAR(rescued.length(), 1.0f, 1e-6f);
}

// Where the squared length leaves the normal range, normalize<scale_policy::any> is the bits of the unit-range twin,
// the record with its largest magnitude brought to one: a power of two scales exactly and cancels in the division by
// the largest magnitude, and so does a decimal scale over components that are powers of two; the plain normalize
// leaves the range at every one of them.
TEST(ComputationsTest, NormalizeAtAnyScaleIsTheUnitRangeTwinsBits) {
    const tdm::fquat twins[] = {
        tdm::fquat{0.3f,    -1.0f, 0.2f,  0.55f },
        tdm::fquat{1.0f,    0.0f,  0.0f,  0.0f  },
        tdm::fquat{0.1f,    0.2f,  -1.0f, 0.5f  },
        tdm::fquat{-0.9f,   0.9f,  1.0f,  -0.9f },
        tdm::fquat{1e-3f,   0.0f,  0.0f,  1.0f  },
        tdm::fquat{0.6f,    0.8f,  0.0f,  -1.0f },
        tdm::fquat{-0.357f, 1.0f,  -0.3f, 0.125f}
    };
    const float powers[] = {std::ldexp(1.0f, 100), std::ldexp(1.0f, -100), std::ldexp(1.0f, 124), std::ldexp(1.0f, -110)};
    for (const tdm::fquat& twin : twins) {
        const tdm::fquat unit = tdm::normalize(twin);
        const tdm::fvec4 unitVec = tdm::normalize(components_of(twin));
        ASSERT_TRUE(same_quat_bits(tdm::normalize<tdm::scale_policy::any>(twin), unit));
        ASSERT_TRUE(same_vec_bits(tdm::normalize<tdm::scale_policy::any>(components_of(twin)), unitVec));
        for (const float power : powers) {
            const tdm::fquat scaled = twin * unfolded(power);
            ASSERT_TRUE(same_quat_bits(tdm::normalize<tdm::scale_policy::any>(scaled), unit)) << power;
            ASSERT_TRUE(same_vec_bits(tdm::normalize<tdm::scale_policy::any>(components_of(scaled)), unitVec)) << power;
            ASSERT_FALSE(std::fabs(tdm::normalize(scaled).length() - 1.0f) < 1e-3f) << power;
            ASSERT_FALSE(std::fabs(tdm::normalize(components_of(scaled)).length() - 1.0f) < 1e-3f) << power;
        }
    }
    const tdm::fquat dyadic[] = {
        tdm::fquat{0.5f,     -0.25f, 1.0f,  0.125f},
        tdm::fquat{1.0f,     1.0f,   0.0f,  -0.5f },
        tdm::fquat{-0.0625f, 1.0f,   0.25f, 0.25f }
    };
    for (const tdm::fquat& twin : dyadic) {
        for (const float scale : {1e30f, 1e-30f, 1e37f, 1e-36f}) {
            ASSERT_TRUE(same_quat_bits(tdm::normalize<tdm::scale_policy::any>(twin * unfolded(scale)), tdm::normalize(twin)))
                << scale;
            ASSERT_TRUE(same_vec_bits(tdm::normalize<tdm::scale_policy::any>(components_of(twin * unfolded(scale))),
                                      tdm::normalize(components_of(twin))))
                << scale;
        }
    }
    // Subnormal records, the largest magnitude lifted: halves and ones scale exactly by a subnormal power of two and
    // by 1e-40, an even multiple of the smallest subnormal.
    const tdm::fquat halves[] = {
        tdm::fquat{1.0f,  1.0f,  0.0f, -0.5f},
        tdm::fquat{0.5f,  -0.5f, 1.0f, 0.0f },
        tdm::fquat{-1.0f, 0.0f,  0.5f, 0.5f }
    };
    for (const tdm::fquat& twin : halves) {
        for (const float scale : {1e-40f, std::ldexp(1.0f, -140), std::ldexp(1.0f, -148)}) {
            ASSERT_TRUE(same_quat_bits(tdm::normalize<tdm::scale_policy::any>(twin * unfolded(scale)), tdm::normalize(twin)))
                << scale;
            ASSERT_TRUE(same_vec_bits(tdm::normalize<tdm::scale_policy::any>(components_of(twin * unfolded(scale))),
                                      tdm::normalize(components_of(twin))))
                << scale;
        }
    }
    // Equal subnormal components divide to ones, lifted, and the ceiling record's divide to ones, dropped: each
    // normalizes exactly.
    const tdm::fvec3 tiny{1e-39f, 1e-39f, 1e-39f};
    ASSERT_TRUE(tdm::normalize<tdm::scale_policy::any>(tiny) == tdm::normalize(tdm::fvec3{1.0f, 1.0f, 1.0f}));
    ASSERT_TRUE(same_quat_bits(tdm::normalize<tdm::scale_policy::any>(tdm::fquat{1e-39f, 1e-39f, 1e-39f, 1e-39f}),
                               tdm::fquat{0.5f, 0.5f, 0.5f, 0.5f}));
    const float ceiling = unfolded(3.0e38f);
    const tdm::fquat atCeiling{ceiling, -ceiling, ceiling, ceiling};
    const tdm::fquat half{0.5f, -0.5f, 0.5f, 0.5f};
    ASSERT_TRUE(same_quat_bits(tdm::normalize<tdm::scale_policy::any>(atCeiling), half));
    ASSERT_TRUE(same_vec_bits(tdm::normalize<tdm::scale_policy::any>(components_of(atCeiling)), components_of(half)));
    const tdm::fquat subnormal{1e-40f, 0.0f, 0.0f, 2e-40f};
    ASSERT_NEAR(tdm::normalize<tdm::scale_policy::any>(subnormal).length(), 1.0f, 1e-6f);
    ASSERT_NEAR(tdm::normalize<tdm::scale_policy::any>(subnormal).x, 0.4472f, 1e-3f);
    // Zero and non-finite records: NaN throughout, where the plain normalize zeroes the finite components of an
    // infinite one.
    const float infinity = std::numeric_limits<float>::infinity();
    const float nan = std::numeric_limits<float>::quiet_NaN();
    const tdm::fquat degenerate[] = {
        tdm::fquat{0.0f, 0.0f,      0.0f,     0.0f},
        tdm::fquat{0.0f, 0.0f,      infinity, 0.0f},
        tdm::fquat{nan,  0.0f,      0.0f,     1.0f},
        tdm::fquat{1.0f, -infinity, 0.0f,     0.0f}
    };
    for (const tdm::fquat& record : degenerate) {
        ASSERT_TRUE(all_nan(tdm::normalize<tdm::scale_policy::any>(record)));
        ASSERT_TRUE(all_nan(tdm::normalize<tdm::scale_policy::any>(components_of(record))));
    }
    ASSERT_TRUE(all_nan(tdm::normalize(degenerate[0])));
    ASSERT_EQ(tdm::normalize(degenerate[3]).x, 0.0f);
}
