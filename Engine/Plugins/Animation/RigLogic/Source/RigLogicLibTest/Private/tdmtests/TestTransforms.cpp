// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "tdmtests/Defs.h"
#include "tdmtests/Helpers.h"

#include "tdm/TDM.h"

#include <cmath>
#include <cstddef>
#include <cstring>
#include <initializer_list>
#include <limits>
#include <random>
#include <vector>

TEST(TestTransforms, Rotate) {
    using namespace tdm::ang_literals;
    tdm::vec3<float> axis{0.0f, 0.0f, 1.0f};
    auto m = tdm::rotate(axis, tdm::frad{90.0_fdeg}, tdm::rot_dir::positive);
    tdm::vec4<float> v{1.0f, 0.0f, 0.0f, 1.0f};
    auto result = v * m;
    tdm::vec4<float> expected{0.0f, -1.0f, 0.0f, 1.0f};
    ASSERT_VEC_NEAR(result, expected, 0.0001f);
}

TEST(TestTransforms, RotateNegativeDirection) {
    using namespace tdm::ang_literals;
    tdm::vec3<float> axis{0.5f, 0.4f, 0.3f};
    auto m = tdm::rotate(axis, tdm::frad{45.0_fdeg}, tdm::rot_dir::negative);
    tdm::mat4<float> expected{0.853553f,
                              0.417157f,
                              -0.312132f,
                              0.0f,
                              -0.182843f,
                              0.800833f,
                              0.570294f,
                              0.0f,
                              0.487868f,
                              -0.429706f,
                              0.759828f,
                              0.0f,
                              0.0f,
                              0.0f,
                              0.0f,
                              1.0f};
    ASSERT_MAT_NEAR(m, expected, 0.0001f);
}

TEST(TestTransforms, ScaleUniform) {
    auto m = tdm::mat4<float>::identity();
    m = tdm::scale(m, 3.0f);
    tdm::mat4<float> expected{3.0f, 0.0f, 0.0f, 0.0f, 0.0f, 3.0f, 0.0f, 0.0f, 0.0f, 0.0f, 3.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f};
    ASSERT_MAT_NEAR(m, expected, 0.0001f);
}

TEST(TestTransforms, ScaleNonUniform) {
    auto m = tdm::mat4<float>::identity();
    m = tdm::scale(m, tdm::vec3<float>{2.0f, 3.0f, 4.0f});
    tdm::mat4<float> expected{2.0f, 0.0f, 0.0f, 0.0f, 0.0f, 3.0f, 0.0f, 0.0f, 0.0f, 0.0f, 4.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f};
    ASSERT_MAT_NEAR(m, expected, 0.0001f);
}

TEST(TestTransforms, Translate) {
    auto m = tdm::mat4<float>::identity();
    m = tdm::translate(m, tdm::vec3<float>{2.0f, 3.0f, 4.0f});
    tdm::mat4<float> expected{1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 2.0f, 3.0f, 4.0f, 1.0f};
    ASSERT_MAT_NEAR(m, expected, 0.0001f);
}

TEST(TestTransforms, CreateRotationMatrixFromXYZAngles) {
    using namespace tdm::ang_literals;
    tdm::mat4<float> m =
        tdm::rotate<float>(tdm::frad{90.0_fdeg},
                           tdm::frad{0.0_fdeg},
                           tdm::frad{90.0_fdeg},
                           tdm::rot_seq::xyz,
                           tdm::rot_sign{tdm::rot_dir::positive, tdm::rot_dir::positive, tdm::rot_dir::positive});
    tdm::mat4<float> expected{0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f};
    ASSERT_MAT_NEAR(m, expected, 0.0001f);
}

TEST(TestTransforms, CreateRotationMatrixFromXYZAnglesVector) {
    using namespace tdm::ang_literals;
    tdm::mat4<float> m =
        tdm::rotate<float>({tdm::frad{90.0_fdeg}, tdm::frad{0.0_fdeg}, tdm::frad{90.0_fdeg}},
                           tdm::rot_seq::xyz,
                           tdm::rot_sign{tdm::rot_dir::positive, tdm::rot_dir::positive, tdm::rot_dir::positive});
    tdm::mat4<float> expected{0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f};
    ASSERT_MAT_NEAR(m, expected, 0.0001f);
}

TEST(TestTransforms, RotateByXYZAngles) {
    using namespace tdm::ang_literals;
    auto m = tdm::mat4<float>::identity();
    m = tdm::rotate<float>(m,
                           tdm::frad{45.0_fdeg},
                           tdm::frad{0.0_fdeg},
                           tdm::frad{30.0_fdeg},
                           tdm::rot_seq::xyz,
                           tdm::rot_sign{tdm::rot_dir::positive, tdm::rot_dir::positive, tdm::rot_dir::positive});
    tdm::mat4<float> expected{0.866025f,
                              0.5f,
                              0.0f,
                              0.0f,
                              -0.353553f,
                              0.612372f,
                              0.707107f,
                              0.0f,
                              0.353553f,
                              -0.612372f,
                              0.707107f,
                              0.0f,
                              0.0f,
                              0.0f,
                              0.0f,
                              1.0f};
    ASSERT_MAT_NEAR(m, expected, 0.0001f);
}

TEST(TestTransforms, RotateByXYZAnglesVector) {
    using namespace tdm::ang_literals;
    auto m = tdm::mat4<float>::identity();
    m = tdm::rotate<float>(m,
                           {tdm::frad{45.0_fdeg}, tdm::frad{0.0_fdeg}, tdm::frad{30.0_fdeg}},
                           tdm::rot_seq::xyz,
                           tdm::rot_sign{tdm::rot_dir::positive, tdm::rot_dir::positive, tdm::rot_dir::positive});
    tdm::mat4<float> expected{0.866025f,
                              0.5f,
                              0.0f,
                              0.0f,
                              -0.353553f,
                              0.612372f,
                              0.707107f,
                              0.0f,
                              0.353553f,
                              -0.612372f,
                              0.707107f,
                              0.0f,
                              0.0f,
                              0.0f,
                              0.0f,
                              1.0f};
    ASSERT_MAT_NEAR(m, expected, 0.0001f);
}

TEST(TestTransforms, RotateByXYZAnglesNegativeDirection) {
    using namespace tdm::ang_literals;
    constexpr tdm::rot_sign negative_signs{tdm::rot_dir::negative, tdm::rot_dir::negative, tdm::rot_dir::negative};
    auto m = tdm::mat4<float>::identity();
    m = tdm::rotate<float>(m, tdm::frad{45.0_fdeg}, tdm::frad{0.0_fdeg}, tdm::frad{30.0_fdeg}, tdm::rot_seq::xyz, negative_signs);
    tdm::mat4<float> expected{0.8660254f,
                              -0.5f,
                              0.0f,
                              0.0f,
                              0.3535534f,
                              0.6123725f,
                              -0.7071068f,
                              0.0f,
                              0.3535534f,
                              0.6123725f,
                              0.7071068f,
                              0.0f,
                              0.0f,
                              0.0f,
                              0.0f,
                              1.0f};
    ASSERT_MAT_NEAR(m, expected, 0.0001f);
}

namespace {

constexpr tdm::rot_seq rotation_sequences[] =
    {tdm::rot_seq::xyz, tdm::rot_seq::xzy, tdm::rot_seq::yxz, tdm::rot_seq::yzx, tdm::rot_seq::zxy, tdm::rot_seq::zyx};

std::vector<tdm::rot_sign> sign_triples() {
    std::vector<tdm::rot_sign> all;
    const tdm::rot_dir dirs[] = {tdm::rot_dir::positive, tdm::rot_dir::negative};
    for (const auto x : dirs) {
        for (const auto y : dirs) {
            for (const auto z : dirs) {
                all.push_back(tdm::rot_sign{x, y, z});
            }
        }
    }
    return all;
}

// Euler triples in radians: a grid over [-pi, pi] in steps of 30 degrees and, on each axis, the gimbal poses - that
// angle at a quarter turn either way with the other two on the quarter turns.
std::vector<tdm::frad3> angle_triples() {
    std::vector<tdm::frad3> all;
    const float pi = static_cast<float>(tdm::pi());
    for (int i = 0; i < 13; ++i) {
        for (int j = 0; j < 13; ++j) {
            for (int k = 0; k < 13; ++k) {
                all.push_back(tdm::frad3{tdm::frad{-pi + static_cast<float>(i) * (pi / 6.0f)},
                                         tdm::frad{-pi + static_cast<float>(j) * (pi / 6.0f)},
                                         tdm::frad{-pi + static_cast<float>(k) * (pi / 6.0f)}});
            }
        }
    }
    for (std::size_t middle = 0ul; middle < 3ul; ++middle) {
        for (const float sign : {1.0f, -1.0f}) {
            for (int i = 0; i < 5; ++i) {
                for (int k = 0; k < 5; ++k) {
                    float angles[3] = {0.0f, 0.0f, 0.0f};
                    angles[middle] = sign * (pi / 2.0f);
                    angles[(middle + 1ul) % 3ul] = -pi + static_cast<float>(i) * (pi / 2.0f);
                    angles[(middle + 2ul) % 3ul] = -pi + static_cast<float>(k) * (pi / 2.0f);
                    all.push_back(tdm::frad3{tdm::frad{angles[0]}, tdm::frad{angles[1]}, tdm::frad{angles[2]}});
                }
            }
        }
    }
    return all;
}

float signed_unit_of(std::mt19937& generator) {
    return static_cast<float>(generator() >> 8u) * (2.0f / 16777216.0f) - 1.0f;
}

tdm::fquat random_rotation(std::mt19937& generator) {
    tdm::fquat q{signed_unit_of(generator), signed_unit_of(generator), signed_unit_of(generator), signed_unit_of(generator)};
    while (q.length2() < 1e-2f) {
        q = tdm::fquat{signed_unit_of(generator),
                       signed_unit_of(generator),
                       signed_unit_of(generator),
                       signed_unit_of(generator)};
    }
    return tdm::normalize(q);
}

// Unit quaternions: the triples' under every sequence (the gimbal poses among them), random ones, and so that
// mat2quat takes each of its branches, rotations of 1.2 to 3.2 radians about random axes and past 120 degrees about
// each coordinate axis, with the identity and the axis half turns from both hemispheres.
std::vector<tdm::fquat> unit_quaternions() {
    std::vector<tdm::fquat> all;
    const tdm::rot_sign positive{tdm::rot_dir::positive, tdm::rot_dir::positive, tdm::rot_dir::positive};
    for (const tdm::frad3& triple : angle_triples()) {
        for (const tdm::rot_seq sequence : rotation_sequences) {
            all.push_back(tdm::fquat{triple, sequence, positive});
        }
    }
    std::mt19937 generator{2026u};
    for (int n = 0; n < 3000; ++n) {
        all.push_back(random_rotation(generator));
    }
    for (int n = 0; n < 1000; ++n) {
        tdm::fvec3 axis{signed_unit_of(generator), signed_unit_of(generator), signed_unit_of(generator)};
        while (tdm::dot(axis, axis) < 1e-2f) {
            axis = tdm::fvec3{signed_unit_of(generator), signed_unit_of(generator), signed_unit_of(generator)};
        }
        const float half = 1.1f + 0.5f * signed_unit_of(generator);
        const tdm::fvec3 imaginary = tdm::normalize(axis) * std::sin(half);
        all.push_back(tdm::fquat{imaginary[0], imaginary[1], imaginary[2], std::cos(half)});
    }
    for (tdm::dim_t axis = 0u; axis < 3u; ++axis) {
        for (const float angle : {2.2f, 2.8f, static_cast<float>(tdm::pi()), 3.4f, -2.5f, -3.0f}) {
            all.push_back(tdm::rotation_about(axis, tdm::frad{angle}));
        }
        for (const float sign : {1.0f, -1.0f}) {
            float components[4] = {0.0f, 0.0f, 0.0f, 0.0f};
            components[axis] = sign;
            all.push_back(tdm::fquat{components[0], components[1], components[2], components[3]});
        }
    }
    all.push_back(tdm::fquat{});
    all.push_back(-tdm::fquat{});
    return all;
}

// The arm mat2quat takes for a matrix: 0 on the trace, 1 to 3 on that diagonal term.
std::size_t branch_of(const tdm::fmat3& m) {
    if (tdm::trace(m) > 0.0f) {
        return 0ul;
    }
    if (m(0, 0) > m(1, 1) && m(0, 0) > m(2, 2)) {
        return 1ul;
    }
    return m(1, 1) > m(2, 2) ? 2ul : 3ul;
}

float branch_component(const tdm::fquat& q, std::size_t branch) {
    return branch == 0ul ? q.w : (branch == 1ul ? q.x : (branch == 2ul ? q.y : q.z));
}

::testing::AssertionResult same_rotation(const tdm::fquat& a, const tdm::fquat& b, float tolerance) {
    const tdm::fquat aligned = (tdm::dot(a, b) < 0.0f) ? -b : b;
    if (std::fabs(a.x - aligned.x) <= tolerance && std::fabs(a.y - aligned.y) <= tolerance &&
        std::fabs(a.z - aligned.z) <= tolerance && std::fabs(a.w - aligned.w) <= tolerance) {
        return ::testing::AssertionSuccess();
    }
    return ::testing::AssertionFailure() << "(" << a.x << ", " << a.y << ", " << a.z << ", " << a.w << ") vs (" << b.x << ", "
                                         << b.y << ", " << b.z << ", " << b.w << ")";
}

// Each product in double, so a scale whose square leaves float's range still multiplies out; each entry finite and
// within the tolerance scaled by the magnitude its terms cancel from (one at least), so a translation row that
// cancels a large translation is judged by that translation and a wrong block entry by nothing but itself.
template<typename T>
::testing::AssertionResult product_is_identity(const tdm::mat4<T>& a, const tdm::mat4<T>& b, double tolerance) {
    for (tdm::dim_t row = 0u; row < 4u; ++row) {
        for (tdm::dim_t col = 0u; col < 4u; ++col) {
            double sum = 0.0;
            double magnitude = 1.0;
            for (tdm::dim_t j = 0u; j < 4u; ++j) {
                const double lhs = a(row, j);
                const double rhs = b(j, col);
                sum += lhs * rhs;
                magnitude = std::fmax(magnitude, std::fabs(lhs * rhs));
            }
            const double expected = (row == col) ? 1.0 : 0.0;
            if (!std::isfinite(magnitude) || !(std::fabs(sum - expected) <= tolerance * magnitude)) {
                return ::testing::AssertionFailure() << "(" << row << ", " << col << "): " << sum;
            }
        }
    }
    return ::testing::AssertionSuccess();
}

template<typename T>
::testing::AssertionResult inverts_to_identity(const tdm::mat4<T>& m, const tdm::mat4<T>& inverse, double tolerance) {
    const ::testing::AssertionResult right = product_is_identity(m, inverse, tolerance);
    if (!right) {
        return ::testing::AssertionFailure() << "m * inverse " << right.message();
    }
    const ::testing::AssertionResult left = product_is_identity(inverse, m, tolerance);
    if (!left) {
        return ::testing::AssertionFailure() << "inverse * m " << left.message();
    }
    return ::testing::AssertionSuccess();
}

template<typename T>
tdm::mat4<T> transform_of(const tdm::vec3<T>& scale, const tdm::quat<T>& rotation, const tdm::vec3<T>& translation) {
    return tdm::scale(scale) * tdm::rotate(rotation) * tdm::translate(translation);
}

// The affine inverse with the linear block inverted as it stands: what affine::inverse is wherever this stays in range.
template<tdm::dim_t N, typename T>
tdm::mat<N, N, T> unscaled_affine_inverse(const tdm::mat<N, N, T>& m) {
    const tdm::mat<N - 1, N - 1, T> inverted = tdm::inverse(m.template submat<N - 1, N - 1>(0u, 0u));
    tdm::vec<N - 1, T> translation;
    for (tdm::dim_t col = 0u; col < N - 1; ++col) {
        translation[col] = m(N - 1, col);
    }
    translation = -(translation * inverted);
    tdm::mat<N, N, T> out = tdm::mat<N, N, T>::identity();
    for (tdm::dim_t row = 0u; row < N - 1; ++row) {
        for (tdm::dim_t col = 0u; col < N - 1; ++col) {
            out(row, col) = inverted(row, col);
        }
        out(N - 1, row) = translation[row];
    }
    return out;
}

template<tdm::dim_t N, typename T>
bool identical_bits(const tdm::mat<N, N, T>& a, const tdm::mat<N, N, T>& b) {
    return std::memcmp(&a, &b, sizeof(a)) == 0;
}

template<tdm::dim_t N, typename T>
bool all_finite(const tdm::mat<N, N, T>& m) {
    for (tdm::dim_t row = 0u; row < N; ++row) {
        for (tdm::dim_t col = 0u; col < N; ++col) {
            if (!std::isfinite(m(row, col))) {
                return false;
            }
        }
    }
    return true;
}

template<tdm::dim_t N, typename T>
tdm::mat<N, N, T> with_translation_scaled(const tdm::mat<N, N, T>& m, int exponent) {
    tdm::mat<N, N, T> out = m;
    for (tdm::dim_t col = 0u; col < N - 1; ++col) {
        out(N - 1, col) = std::ldexp(m(N - 1, col), exponent);
    }
    return out;
}

// Where the unscaled inverse leaves the range, the one of the translation brought down eight binades stays in it: the
// inverse is that one with its translation row brought back up, to infinity where the result itself leaves the range.
template<tdm::dim_t N, typename T>
::testing::AssertionResult is_the_unscaled_inverse_of_the_shrunk_translation(const tdm::mat<N, N, T>& m,
                                                                             const tdm::mat<N, N, T>& inverse) {
    const tdm::mat<N, N, T> shrunk = unscaled_affine_inverse(with_translation_scaled(m, -8));
    if (!all_finite(shrunk)) {
        return ::testing::AssertionFailure() << "the shrunk translation's unscaled inverse leaves the range";
    }
    const tdm::mat<N, N, T> expected = with_translation_scaled(shrunk, 8);
    if (!identical_bits(inverse, expected)) {
        ::testing::AssertionResult failure = ::testing::AssertionFailure();
        for (tdm::dim_t col = 0u; col < N - 1; ++col) {
            failure << "(" << N - 1 << ", " << col << "): " << inverse(N - 1, col) << " vs " << expected(N - 1, col) << "; ";
        }
        return failure;
    }
    return ::testing::AssertionSuccess();
}

bool within_an_ulp(float value, float expected) {
    if (!std::isfinite(expected)) {
        return value == expected;
    }
    return value == expected || value == std::nextafter(expected, std::numeric_limits<float>::infinity()) ||
           value == std::nextafter(expected, -std::numeric_limits<float>::infinity());
}

template<typename T>
tdm::mat4<T> random_transform(std::mt19937& generator, int exponent) {
    const tdm::vec3<T> scale{static_cast<T>(0.25f + 1.875f * (signed_unit_of(generator) + 1.0f)),
                             static_cast<T>(0.25f + 1.875f * (signed_unit_of(generator) + 1.0f)),
                             static_cast<T>(0.25f + 1.875f * (signed_unit_of(generator) + 1.0f))};
    const tdm::fquat q = random_rotation(generator);
    const tdm::quat<T> rotation{static_cast<T>(q.x), static_cast<T>(q.y), static_cast<T>(q.z), static_cast<T>(q.w)};
    const T magnitude = std::ldexp(static_cast<T>(1.0f + 0.5f * (signed_unit_of(generator) + 1.0f)), exponent);
    const tdm::vec3<T> translation{magnitude * static_cast<T>(signed_unit_of(generator)),
                                   magnitude * static_cast<T>(signed_unit_of(generator)),
                                   magnitude * static_cast<T>(signed_unit_of(generator))};
    return transform_of(scale, rotation, translation);
}

}  // namespace

TEST(TestTransforms, QuatToMatrixIsEulerToMatrixInEverySequenceAndSign) {
    const std::vector<tdm::rot_sign> signs = sign_triples();
    for (const tdm::frad3& triple : angle_triples()) {
        for (const tdm::rot_seq sequence : rotation_sequences) {
            for (const tdm::rot_sign& sign : signs) {
                const tdm::fquat q{triple, sequence, sign};
                const tdm::fmat3 fromQuat = tdm::quat2mat(q);
                const tdm::fmat3 fromEuler = tdm::euler2mat(triple, sequence, sign);
                ASSERT_MAT_NEAR(fromQuat, fromEuler, 5e-6f);
                const tdm::fmat4 rotatedByQuat = tdm::rotate(q);
                const tdm::fmat4 rotatedByEuler = tdm::rotate(triple, sequence, sign);
                ASSERT_MAT_NEAR(rotatedByQuat, rotatedByEuler, 5e-6f);
            }
        }
    }
}

TEST(TestTransforms, MatrixToQuatRoundTripsThroughEveryBranchWithTheBranchComponentPositive) {
    std::size_t taken[4] = {0ul, 0ul, 0ul, 0ul};
    for (const tdm::fquat& q : unit_quaternions()) {
        const tdm::fmat3 m = tdm::quat2mat(q);
        const tdm::fquat back = tdm::mat2quat(m);
        const std::size_t branch = branch_of(m);
        ++taken[branch];
        ASSERT_TRUE(same_rotation(back, q, 1e-5f)) << "branch " << branch;
        ASSERT_GE(branch_component(back, branch), 0.0f) << "branch " << branch;
        ASSERT_NEAR(back.length(), 1.0f, 1e-5f) << "branch " << branch;
        const tdm::fmat3 again = tdm::quat2mat(back);
        ASSERT_MAT_NEAR(again, m, 1e-5f);
    }
    for (const std::size_t count : taken) {
        ASSERT_GT(count, 0ul);
    }
}

TEST(TestTransforms, MatrixToQuatOfTheIdentityAndTheAxisHalfTurnsIsExact) {
    ASSERT_EQ(tdm::mat2quat(tdm::fmat3::identity()), tdm::fquat{});
    ASSERT_EQ(tdm::mat2quat(tdm::quat2mat(-tdm::fquat{})), tdm::fquat{});
    for (tdm::dim_t axis = 0u; axis < 3u; ++axis) {
        float components[4] = {0.0f, 0.0f, 0.0f, 0.0f};
        components[axis] = 1.0f;
        const tdm::fquat half{components[0], components[1], components[2], components[3]};
        ASSERT_EQ(tdm::mat2quat(tdm::quat2mat(half)), half) << axis;
        ASSERT_EQ(tdm::mat2quat(tdm::quat2mat(-half)), half) << axis;
    }
}

TEST(TestTransforms, RotateByAQuaternionIsItsRotationOverTheIdentity) {
    const tdm::fquat q = tdm::normalize(tdm::fquat{0.3f, -0.5f, 0.2f, 0.8f});
    const tdm::fmat3 block = tdm::quat2mat(q);
    const tdm::fmat4 m = tdm::rotate(q);
    for (tdm::dim_t row = 0u; row < 3u; ++row) {
        for (tdm::dim_t col = 0u; col < 3u; ++col) {
            ASSERT_EQ(m(row, col), block(row, col));
        }
        ASSERT_EQ(m(row, 3), 0.0f);
        ASSERT_EQ(m(3, row), 0.0f);
    }
    ASSERT_EQ(m(3, 3), 1.0f);
    const tdm::fmat4 base = tdm::translate(tdm::fvec3{1.0f, 2.0f, 3.0f});
    ASSERT_EQ(tdm::rotate(base, q), base * m);
}

// The matrix path within 24 epsilon for components up to 3 (16 measured over twenty million pairs), the q and -q
// values equal (an exact zero's sign aside), the identity exact.
TEST(TestTransforms, RotateAVectorByAQuaternionIsItsMatrixsRotationWithinRounding) {
    std::mt19937 generator{11u};
    std::vector<tdm::fvec3> points;
    for (int n = 0; n < 48; ++n) {
        points.push_back(
            tdm::fvec3{3.0f * signed_unit_of(generator), 3.0f * signed_unit_of(generator), 3.0f * signed_unit_of(generator)});
    }
    points.push_back(tdm::fvec3{});
    points.push_back(tdm::fvec3{1.0f, 0.0f, 0.0f});
    points.push_back(tdm::fvec3{-0.0f, -1.0f, 0.0f});
    const float tolerance = 8.0f * 3.0f * std::numeric_limits<float>::epsilon();
    for (const tdm::fquat& q : unit_quaternions()) {
        const tdm::fmat3 m = tdm::quat2mat(q);
        for (const tdm::fvec3& v : points) {
            const tdm::fvec3 rotated = tdm::rotate(v, q);
            const tdm::fvec3 byMatrix = v * m;
            ASSERT_VEC_NEAR(rotated, byMatrix, tolerance);
            ASSERT_EQ(tdm::rotate(v, -q), rotated);
            const tdm::fvec3 back = tdm::rotate(rotated, tdm::conjugate(q));
            ASSERT_VEC_NEAR(back, v, 2e-5f);
        }
    }
    // The quarter turn about z takes x to +y, as the matrix of the quaternion does; the identity leaves a vector as
    // it is.
    const tdm::fvec3 turned = tdm::rotate(tdm::fvec3{1.0f, 0.0f, 0.0f}, tdm::rotation_about(2u, tdm::frad{1.5707964f}));
    const tdm::fvec3 expected{0.0f, 1.0f, 0.0f};
    ASSERT_VEC_NEAR(turned, expected, 1e-6f);
    const tdm::fvec3 v{0.3f, -0.7f, 2.0f};
    ASSERT_EQ(tdm::rotate(v, tdm::fquat{}), v);
}

TEST(TestTransforms, AffineInverseIsTheUnscaledInverseBitForBitWhereThatStaysInRange) {
    std::mt19937 generator{7u};
    for (int n = 0; n < 2000; ++n) {
        const tdm::fvec3 scale{0.25f + 1.875f * (signed_unit_of(generator) + 1.0f),
                               0.25f + 1.875f * (signed_unit_of(generator) + 1.0f),
                               0.25f + 1.875f * (signed_unit_of(generator) + 1.0f)};
        const tdm::fvec3 translation{2.0f * signed_unit_of(generator),
                                     2.0f * signed_unit_of(generator),
                                     2.0f * signed_unit_of(generator)};
        const tdm::fmat4 m = transform_of(scale, random_rotation(generator), translation);
        const tdm::fmat4 inverse = tdm::affine::inverse(m);
        ASSERT_TRUE(identical_bits(inverse, unscaled_affine_inverse(m))) << n;
        ASSERT_TRUE(inverts_to_identity(m, inverse, 1e-5)) << n;
        const tdm::fmat4 general = tdm::inverse(m);
        ASSERT_MAT_NEAR(inverse, general, 1e-4f);
    }
    // Translations of a magnitude anywhere from 2^-100 to the ceiling of the range, then in the ceiling's binade; the
    // double sweep forgoes the identity oracle, whose double products overflow there.
    for (int n = 0; n < 4000; ++n) {
        const int exponent = n < 2000 ? -100 + static_cast<int>(generator() % 228u) : 127;
        const tdm::fmat4 m = random_transform<float>(generator, exponent);
        const tdm::fmat4 inverse = tdm::affine::inverse(m);
        const tdm::fmat4 unscaled = unscaled_affine_inverse(m);
        if (all_finite(unscaled)) {
            ASSERT_TRUE(identical_bits(inverse, unscaled)) << n;
            ASSERT_TRUE(inverts_to_identity(m, inverse, 1e-5)) << n;
        } else {
            ASSERT_TRUE(is_the_unscaled_inverse_of_the_shrunk_translation(m, inverse)) << n;
        }
    }
    for (int n = 0; n < 4000; ++n) {
        const int exponent = n < 2000 ? -1000 + static_cast<int>(generator() % 2024u) : 1023;
        const tdm::mat4<double> m = random_transform<double>(generator, exponent);
        const tdm::mat4<double> inverse = tdm::affine::inverse(m);
        const tdm::mat4<double> unscaled = unscaled_affine_inverse(m);
        if (all_finite(unscaled)) {
            ASSERT_TRUE(identical_bits(inverse, unscaled)) << n;
        } else {
            ASSERT_TRUE(is_the_unscaled_inverse_of_the_shrunk_translation(m, inverse)) << n;
        }
    }
}

// The unit-magnitude inverse of this block, [[0.8, -0.4], [0.4, 0.8]], sums 1.2 t for the first component of the
// inverse translation, out of float's range for t past 0.83 of its ceiling, where the result, (-0.6 t, -0.2 t), is
// inside it: the translation goes into the product at unit magnitude and comes back by its own power of two.
TEST(TestTransforms, AffineInverseTranslationAtTheCeilingOfTheRangeIsTheUnscaledInverseBitForBit) {
    const float ceiling = std::numeric_limits<float>::max();
    const tdm::fmat3 trigger{
        tdm::fvec3{2.0f,    1.0f,    0.0f},
        tdm::fvec3{-1.0f,   2.0f,    0.0f},
        tdm::fvec3{ceiling, ceiling, 1.0f}
    };
    const tdm::fmat3 inverse = tdm::affine::inverse(trigger);
    ASSERT_TRUE(all_finite(inverse));
    ASSERT_TRUE(identical_bits(inverse, unscaled_affine_inverse(trigger)));
    const tdm::mat3<double> wide{
        tdm::vec3<double>{2.0,                          1.0,                          0.0},
        tdm::vec3<double>{-1.0,                         2.0,                          0.0},
        tdm::vec3<double>{static_cast<double>(ceiling), static_cast<double>(ceiling), 1.0}
    };
    const tdm::mat3<double> reference = tdm::affine::inverse(wide);
    for (tdm::dim_t row = 0u; row < 3u; ++row) {
        for (tdm::dim_t col = 0u; col < 3u; ++col) {
            ASSERT_TRUE(within_an_ulp(inverse(row, col), static_cast<float>(reference(row, col)))) << row << " " << col;
        }
    }
    ASSERT_LT(inverse(2, 0), -0.59f * ceiling);
    ASSERT_GT(inverse(2, 0), -0.61f * ceiling);
    for (const float fraction : {0.0f, 0.5f, 0.83f, 0.99f, 1.0f}) {
        const float t = fraction * ceiling;
        const tdm::fmat4 m{
            tdm::fvec4{2.0f,  1.0f, 0.0f, 0.0f},
            tdm::fvec4{-1.0f, 2.0f, 0.0f, 0.0f},
            tdm::fvec4{0.0f,  0.0f, 1.0f, 0.0f},
            tdm::fvec4{t,     t,    0.0f, 1.0f}
        };
        const tdm::fmat4 embedded = tdm::affine::inverse(m);
        ASSERT_TRUE(all_finite(embedded)) << fraction;
        ASSERT_TRUE(identical_bits(embedded, unscaled_affine_inverse(m))) << fraction;
        ASSERT_TRUE(inverts_to_identity(m, embedded, 1e-5)) << fraction;
    }
    const double wide_ceiling = std::numeric_limits<double>::max();
    const tdm::mat3<double> wide_trigger{
        tdm::vec3<double>{2.0,          1.0,          0.0},
        tdm::vec3<double>{-1.0,         2.0,          0.0},
        tdm::vec3<double>{wide_ceiling, wide_ceiling, 1.0}
    };
    const tdm::mat3<double> wide_inverse = tdm::affine::inverse(wide_trigger);
    ASSERT_TRUE(all_finite(wide_inverse));
    ASSERT_TRUE(identical_bits(wide_inverse, unscaled_affine_inverse(wide_trigger)));
}

// A translation whose components span more than float's exponent range apart: over diag(1e-30, 1, 1) the component
// 1e-30 inverts to -1 beside the 1e30 that inverts to itself, each term of the product carried by its own power of
// two. The float inverse is the double one over the same record, narrowed, and composes with the matrix to the
// identity's translation.
TEST(TestTransforms, AffineInverseKeepsATranslationComponentTheExponentSpanBelowTheLargest) {
    const tdm::fmat4 m{
        tdm::fvec4{1e-30f, 0.0f,  0.0f, 0.0f},
        tdm::fvec4{0.0f,   1.0f,  0.0f, 0.0f},
        tdm::fvec4{0.0f,   0.0f,  1.0f, 0.0f},
        tdm::fvec4{1e-30f, 1e30f, 0.0f, 1.0f}
    };
    tdm::mat4<double> wide;
    for (tdm::dim_t row = 0u; row < 4u; ++row) {
        for (tdm::dim_t col = 0u; col < 4u; ++col) {
            wide(row, col) = static_cast<double>(m(row, col));
        }
    }
    const tdm::fmat4 inverse = tdm::affine::inverse(m);
    const tdm::mat4<double> reference = tdm::affine::inverse(wide);
    for (tdm::dim_t row = 0u; row < 4u; ++row) {
        for (tdm::dim_t col = 0u; col < 4u; ++col) {
            ASSERT_TRUE(within_an_ulp(inverse(row, col), static_cast<float>(reference(row, col)))) << row << " " << col;
        }
    }
    ASSERT_EQ(inverse(3, 0), -1.0f);
    ASSERT_EQ(inverse(3, 1), -1e30f);
    ASSERT_EQ(inverse(3, 2), 0.0f);
    ASSERT_TRUE(identical_bits(inverse, unscaled_affine_inverse(m)));
    const tdm::fmat4 composed = m * inverse;
    for (tdm::dim_t col = 0u; col < 3u; ++col) {
        ASSERT_EQ(composed(3, col), 0.0f) << col;
    }
}

// A term keeps its bits beside a component the exponent span above it that has no term in its column: 1 + 2^-23
// against 2^127 under a permutation, 2 against 2^127 under a scale of 1.5, 2^-100 against 2^100 under a scale of
// 2^-100. Each is the unscaled inverse bit for bit.
TEST(TestTransforms, AffineInverseTranslationTermKeepsItsBitsBesideALargerComponentOfAnotherColumn) {
    const tdm::fmat3 spanned{
        tdm::fvec3{0.0f, 1.0f, 0.0f},
        tdm::fvec3{1.0f, 0.0f, 0.0f},
        tdm::fvec3{std::ldexp(1.0f, 127), 1.0f + std::ldexp(1.0f, -23), 1.0f}
    };
    const tdm::fmat3 inverse = tdm::affine::inverse(spanned);
    ASSERT_EQ(inverse(2, 0), -(1.0f + std::ldexp(1.0f, -23)));
    ASSERT_EQ(inverse(2, 1), -std::ldexp(1.0f, 127));
    ASSERT_TRUE(identical_bits(inverse, unscaled_affine_inverse(spanned)));
    const tdm::fmat3 stretched{
        tdm::fvec3{1.0f, 0.0f, 0.0f},
        tdm::fvec3{0.0f, 1.5f, 0.0f},
        tdm::fvec3{std::ldexp(1.0f, 127), 2.0f, 1.0f}
    };
    ASSERT_TRUE(identical_bits(tdm::affine::inverse(stretched), unscaled_affine_inverse(stretched)));
    const tdm::fmat3 erased{
        tdm::fvec3{std::ldexp(1.0f, -100), 0.0f, 0.0f},
        tdm::fvec3{0.0f, 1.0f, 0.0f},
        tdm::fvec3{std::ldexp(1.0f, -100), std::ldexp(1.0f, 100), 1.0f}
    };
    const tdm::fmat3 erased_inverse = tdm::affine::inverse(erased);
    ASSERT_EQ(erased_inverse(2, 0), -1.0f);
    ASSERT_EQ(erased_inverse(2, 1), -std::ldexp(1.0f, 100));
    ASSERT_TRUE(identical_bits(erased_inverse, unscaled_affine_inverse(erased)));
}

// A term is carried by the exponent of its inverse entry as by its component's: under a rotation by 2^-149 the term
// 2^127 * -2^-149 meets 2^-23 * 1, a term of its own size, and sums with it to 2^-23 where the components' exponents
// alone rounded the second away and returned 2^-22, and 1.5 * 2^127 through the subnormal entry keeps the bit a
// product formed at the entry's own magnitude rounds off. Each is the unscaled inverse bit for bit.
TEST(TestTransforms, AffineInverseTranslationTermIsCarriedByTheExponentOfItsInverseEntry) {
    const float least = std::ldexp(1.0f, -149);
    const tdm::fmat3 turned{
        tdm::fvec3{1.0f, least, 0.0f},
        tdm::fvec3{-least, 1.0f, 0.0f},
        tdm::fvec3{std::ldexp(1.0f, 127), std::ldexp(1.0f, -23), 1.0f}
    };
    const tdm::fmat3 inverse = tdm::affine::inverse(turned);
    ASSERT_EQ(inverse(2, 0), -std::ldexp(1.0f, 127));
    ASSERT_EQ(inverse(2, 1), std::ldexp(1.0f, -23));
    ASSERT_TRUE(identical_bits(inverse, unscaled_affine_inverse(turned)));
    const tdm::fmat3 odd{
        tdm::fvec3{1.0f, least, 0.0f},
        tdm::fvec3{-least, 1.0f, 0.0f},
        tdm::fvec3{std::ldexp(1.5f, 127), 0.0f, 1.0f}
    };
    const tdm::fmat3 odd_inverse = tdm::affine::inverse(odd);
    ASSERT_EQ(odd_inverse(2, 1), std::ldexp(1.5f, -22));
    ASSERT_TRUE(identical_bits(odd_inverse, unscaled_affine_inverse(odd)));
}

// A column's terms are summed in row order, as the unscaled inverse sums them, bit for bit: a term of unit size ahead
// of two of 2^29 that cancel is absorbed by the first. The sum is conditioned no better: one ulp of one block entry
// moves the exact inverse translation, the double one over the same record, further than the float one stands from
// it.
TEST(TestTransforms, AffineInverseTranslationSumIsTheUnscaledInversesInRowOrder) {
    const float a = std::sqrt(0.5f);
    const float distant = std::ldexp(1.0f, 30);
    const tdm::fmat4 m{
        tdm::fvec4{a,    0.5f,    0.5f,     0.0f},
        tdm::fvec4{0.0f, a,       -a,       0.0f},
        tdm::fvec4{-a,   0.5f,    0.5f,     0.0f},
        tdm::fvec4{1.0f, distant, -distant, 1.0f}
    };
    tdm::fmat4 nudged = m;
    nudged(1, 1) = std::nextafter(a, 1.0f);
    tdm::mat4<double> wide;
    tdm::mat4<double> wide_nudged;
    for (tdm::dim_t row = 0u; row < 4u; ++row) {
        for (tdm::dim_t col = 0u; col < 4u; ++col) {
            wide(row, col) = static_cast<double>(m(row, col));
            wide_nudged(row, col) = static_cast<double>(nudged(row, col));
        }
    }
    const tdm::fmat4 inverse = tdm::affine::inverse(m);
    ASSERT_TRUE(identical_bits(inverse, unscaled_affine_inverse(m)));
    ASSERT_EQ(inverse(3, 0), 0.0f);
    const tdm::mat4<double> reference = tdm::affine::inverse(wide);
    const tdm::mat4<double> moved = tdm::affine::inverse(wide_nudged);
    ASSERT_NEAR(reference(3, 0), -std::sqrt(0.5), 1e-7);
    for (const tdm::dim_t col : {tdm::dim_t{0u}, tdm::dim_t{2u}}) {
        ASSERT_LT(std::abs(static_cast<double>(inverse(3, col)) - reference(3, col)), 1.0) << col;
        ASSERT_GT(std::abs(moved(3, col) - reference(3, col)), 40.0) << col;
    }
}

// A term the exponent span below larger terms of its own column rounds to zero under the sum's exponent, and stays
// lost where the larger ones cancel: 2^100 - 2^100 - 2^-100 sums to zero where the unscaled inverse keeps 2^-100.
// Outside the contract; pinned so a change is noticed.
TEST(TestTransforms, AffineInverseTranslationTermTheExponentSpanBelowItsColumnsLargestRoundsThere) {
    const float huge = std::ldexp(1.0f, 100);
    const float tiny = std::ldexp(1.0f, -100);
    const tdm::fmat4 sheared{
        tdm::fvec4{1.0f, 0.0f, 0.0f, 0.0f},
        tdm::fvec4{1.0f, 1.0f, 0.0f, 0.0f},
        tdm::fvec4{1.0f, 0.0f, 1.0f, 0.0f},
        tdm::fvec4{huge, huge, tiny, 1.0f}
    };
    const tdm::fmat4 inverse = tdm::affine::inverse(sheared);
    ASSERT_EQ(inverse(3, 0), 0.0f);
    ASSERT_EQ(inverse(3, 1), -huge);
    ASSERT_EQ(inverse(3, 2), -tiny);
    ASSERT_EQ(unscaled_affine_inverse(sheared)(3, 0), tiny);
}

// A subnormal translation's unscaled inverse rounds each product on the subnormal grid and sums the roundings; the
// affine inverse sums at unit magnitude and rounds once, into the subnormals, on the way back - the inverse of the
// translation scaled up, scaled back. Outside the contract, the unscaled inverse having left the range; pinned so a
// change is noticed.
TEST(TestTransforms, AffineInverseOfASubnormalTranslationRoundsOnceWhereTheUnscaledInverseRoundsEveryProduct) {
    const float subnormal = std::ldexp(1.0f, -130);
    const tdm::fmat3 m{
        tdm::fvec3{0.6f,      0.8f,      0.0f},
        tdm::fvec3{-0.8f,     0.6f,      0.0f},
        tdm::fvec3{subnormal, subnormal, 1.0f}
    };
    const tdm::fmat3 inverse = tdm::affine::inverse(m);
    ASSERT_TRUE(identical_bits(inverse, with_translation_scaled(tdm::affine::inverse(with_translation_scaled(m, 100)), -100)));
    const tdm::fmat3 unscaled = unscaled_affine_inverse(m);
    ASSERT_EQ(inverse(2, 0), unscaled(2, 0));
    ASSERT_NE(inverse(2, 1), unscaled(2, 1));
    ASSERT_EQ(inverse(2, 1), std::nextafter(unscaled(2, 1), std::numeric_limits<float>::infinity()));
}

TEST(TestTransforms, AffineInverseInvertsAUniformScaleAnywhereInFloatsRange) {
    const tdm::fquat rotation = tdm::normalize(tdm::fquat{0.3f, -0.5f, 0.2f, 0.8f});
    for (const float s : {1e-20f, 1e-14f, 1e-13f, 1e-5f, 1.0f, 1e5f, 1e13f, 1e15f, 1e20f, 1e30f}) {
        const tdm::fmat4 m = transform_of(tdm::fvec3{s, s, s}, rotation, tdm::fvec3{0.5f * s, -1.5f * s, 2.0f * s});
        const tdm::fmat4 inverse = tdm::affine::inverse(m);
        ASSERT_TRUE(inverts_to_identity(m, inverse, 1e-5)) << s;
    }
    // The block inverted as it stands has no answer at the ends: the determinant underflows to zero at one, the
    // cofactors overflow at the other.
    for (const float s : {1e-20f, 1e30f}) {
        const tdm::fmat4 m = transform_of(tdm::fvec3{s, s, s}, rotation, tdm::fvec3{0.5f * s, -1.5f * s, 2.0f * s});
        ASSERT_FALSE(inverts_to_identity(m, unscaled_affine_inverse(m), 1e-5)) << s;
    }
    const tdm::quat<double> wide = tdm::normalize(tdm::quat<double>{0.3, -0.5, 0.2, 0.8});
    for (const double s : {1e-150, 1e150}) {
        const tdm::mat4<double> m = transform_of(tdm::vec3<double>{s, s, s}, wide, tdm::vec3<double>{0.5 * s, -1.5 * s, 2.0 * s});
        ASSERT_TRUE(inverts_to_identity(m, tdm::affine::inverse(m), 1e-12)) << s;
    }
}

TEST(TestTransforms, AffineInverseInvertsAScaleSpanningFloatsRangeAcrossAxes) {
    // A signed permutation of the axes, so the block's cofactors keep their exact zeros.
    const tdm::fmat4 permutation{
        tdm::fvec4{0.0f, 0.0f,  -1.0f, 0.0f},
        tdm::fvec4{1.0f, 0.0f,  0.0f,  0.0f},
        tdm::fvec4{0.0f, -1.0f, 0.0f,  0.0f},
        tdm::fvec4{0.0f, 0.0f,  0.0f,  1.0f}
    };
    const tdm::fvec3 scales[] = {
        tdm::fvec3{1e-25f, 1e-25f, 1e20f },
        tdm::fvec3{1e20f,  1e-25f, 1e-25f},
        tdm::fvec3{1e-25f, 1e20f,  1e-25f},
        tdm::fvec3{1e-10f, 1e-10f, 1e20f },
        tdm::fvec3{1e-30f, 1.0f,   1e30f },
        tdm::fvec3{1e-30f, 1e-30f, 1e30f }
    };
    for (const tdm::fvec3& scale : scales) {
        const float smallest = std::fmin(scale[0], std::fmin(scale[1], scale[2]));
        const tdm::fvec3 translation{0.5f * smallest, -1.5f * smallest, 2.0f * smallest};
        const tdm::fmat4 aligned = tdm::scale(scale) * tdm::translate(translation);
        ASSERT_TRUE(inverts_to_identity(aligned, tdm::affine::inverse(aligned), 1e-5)) << scale[0] << " " << scale[2];
        const tdm::fmat4 permuted = tdm::scale(scale) * permutation * tdm::translate(translation);
        ASSERT_TRUE(inverts_to_identity(permuted, tdm::affine::inverse(permuted), 1e-5)) << scale[0] << " " << scale[2];
    }
    // The block inverted as it stands loses the large axis: its cofactor, the product of the two small scales,
    // underflows to zero while the determinant stays normal, so that axis inverts to zero.
    const tdm::fmat4 m = tdm::scale(tdm::fvec3{1e-25f, 1e-25f, 1e20f}) * tdm::translate(tdm::fvec3{1e-25f, 1e-25f, 1e-25f});
    ASSERT_TRUE(std::isnormal(tdm::determinant(m)));
    ASSERT_EQ(unscaled_affine_inverse(m)(2, 2), 0.0f);
    ASSERT_NEAR(tdm::affine::inverse(m)(2, 2), 1e-20f, 1e-26f);
    // The limit is the axis itself: a scale whose reciprocal leaves float's range inverts to infinity.
    const tdm::fmat4 beyond = tdm::scale(tdm::fvec3{1e-40f, 1.0f, 1.0f});
    ASSERT_EQ(tdm::affine::inverse(beyond)(0, 0), std::numeric_limits<float>::infinity());
    ASSERT_FALSE(inverts_to_identity(beyond, tdm::affine::inverse(beyond), 1e-5));
}

TEST(TestTransforms, AffineInverseOfAZeroRowOrANonFiniteEntryIsTheZeroMatrix) {
    tdm::fmat4 collapsed = tdm::translate(tdm::fvec3{1.0f, 2.0f, 3.0f});
    collapsed[1] = tdm::fvec4{};
    ASSERT_EQ(tdm::affine::inverse(collapsed), tdm::fmat4{});
    ASSERT_EQ(tdm::inverse(collapsed), tdm::fmat4{});
    tdm::fmat4 unbounded = tdm::translate(tdm::fvec3{1.0f, 2.0f, 3.0f});
    unbounded(0, 0) = std::numeric_limits<float>::infinity();
    ASSERT_EQ(tdm::affine::inverse(unbounded), tdm::fmat4{});
    tdm::fmat4 undefined = tdm::translate(tdm::fvec3{1.0f, 2.0f, 3.0f});
    undefined(2, 1) = std::numeric_limits<float>::quiet_NaN();
    ASSERT_EQ(tdm::affine::inverse(undefined), tdm::fmat4{});
    // The translation is read, never judged: a non-finite component propagates as it does through inverse, infinite
    // where the block's inverse carries it, NaN where a zero of that inverse meets it.
    tdm::fmat4 displaced = tdm::scale(tdm::fvec3{0.25f, 0.25f, 0.25f});
    displaced[3] = tdm::fvec4{std::numeric_limits<float>::infinity(), 2.0f, 3.0f, 1.0f};
    const tdm::fmat4 displaced_inverse = tdm::affine::inverse(displaced);
    ASSERT_EQ(displaced_inverse(3, 0), -std::numeric_limits<float>::infinity());
    ASSERT_TRUE(std::isnan(displaced_inverse(3, 1)));
    ASSERT_TRUE(std::isnan(displaced_inverse(3, 2)));
    ASSERT_TRUE(std::isnan(unscaled_affine_inverse(displaced)(3, 1)));
    ASSERT_TRUE(std::isnan(tdm::inverse(displaced)(3, 1)));
    tdm::fmat4 unplaced = tdm::translate(tdm::fvec3{1.0f, std::numeric_limits<float>::quiet_NaN(), 3.0f});
    ASSERT_TRUE(std::isnan(tdm::affine::inverse(unplaced)(3, 1)));
    ASSERT_TRUE(std::isnan(tdm::inverse(unplaced)(3, 1)));
    // A singular block whose rows are not zero: the sentinel is the whole matrix, not the block alone.
    const tdm::fmat3 dependent{
        tdm::fvec3{1.0f, 1.0f, 0.0f},
        tdm::fvec3{1.0f, 1.0f, 0.0f},
        tdm::fvec3{2.0f, 3.0f, 1.0f}
    };
    ASSERT_EQ(tdm::affine::inverse(dependent), tdm::fmat3{});
}

TEST(TestTransforms, AffineInverseTranslationCancelsAtItsOwnMagnitude) {
    // Formed over the scaled-back inverse the two terms of the first component, 2^140 and -2^140, overflow to
    // opposite infinities and sum to NaN; over the unit-magnitude inverse they meet at 2^40 and cancel to zero.
    const float huge = std::ldexp(1.0f, 100);
    const float tiny = std::ldexp(1.0f, -100);
    const float translation = std::ldexp(1.0f, 40);
    const tdm::fmat3 m{
        tdm::fvec3{tiny,        0.0f,        0.0f},
        tdm::fvec3{1.0f,        1.0f,        0.0f},
        tdm::fvec3{translation, translation, 1.0f}
    };
    const tdm::fmat3 inverse = tdm::affine::inverse(m);
    ASSERT_EQ(inverse(0, 0), huge);
    ASSERT_EQ(inverse(0, 1), 0.0f);
    ASSERT_EQ(inverse(1, 0), -huge);
    ASSERT_EQ(inverse(1, 1), 1.0f);
    ASSERT_EQ(inverse(2, 0), 0.0f);
    ASSERT_EQ(inverse(2, 1), -translation);
    ASSERT_TRUE(std::isnan((tdm::fvec2{translation, translation} * inverse.submat<2, 2>(0u, 0u))[0]));
}

// Blocks that are not a rotation with a scale per row: a dynamic range past the exponent span within a row or
// across the cofactors. Outside the contract; what each produces is pinned so a change is noticed.
TEST(TestTransforms, AffineInverseOutsideTheTransformContractIsTheZeroMatrixOrNonFinite) {
    const float huge = std::ldexp(1.0f, 100);
    // An entry 2^200 below its row's largest underflows under the row's scaling: the block reads as singular, though
    // the raw inverse, [[0, 2^-100], [2^100, -2^100]], is representable.
    const tdm::fmat3 lost{
        tdm::fvec3{huge, std::ldexp(1.0f, -100), 0.0f},
        tdm::fvec3{huge, 0.0f, 0.0f},
        tdm::fvec3{0.0f, 0.0f, 1.0f}
    };
    ASSERT_EQ(tdm::affine::inverse(lost), tdm::fmat3{});
    // Rows of unit magnitude whose determinant, 2^-160, underflows: the cofactor inverse has no answer scaled or raw.
    const float small = std::ldexp(1.0f, -80);
    const tdm::fmat4 thin{
        tdm::fvec4{1.0f, 0.0f,  0.0f,  0.0f},
        tdm::fvec4{1.0f, small, 0.0f,  0.0f},
        tdm::fvec4{1.0f, 0.0f,  small, 0.0f},
        tdm::fvec4{0.0f, 0.0f,  0.0f,  1.0f}
    };
    ASSERT_EQ(tdm::affine::inverse(thin), tdm::fmat4{});
    ASSERT_EQ(tdm::inverse(thin.submat<3, 3>(0u, 0u)), tdm::fmat3{});
    // A block whose unit-magnitude inverse holds 2^140 overflows before the columns are taken back, though the raw
    // inverse, [[2^-100, 0], [-2^40, 2^40]], is representable.
    const tdm::fmat3 steep{
        tdm::fvec3{huge, 0.0f, 0.0f},
        tdm::fvec3{huge, std::ldexp(1.0f, -40), 0.0f},
        tdm::fvec3{0.0f, 0.0f, 1.0f}
    };
    ASSERT_FALSE(std::isfinite(tdm::affine::inverse(steep)(1, 1)));
}

// The rotate families on one rotation: a quaternion carries its direction, so rotate over the quaternion of a
// rotation is the Euler bridge under either sign convention and its conjugate the transpose; the axis-angle rotate,
// the column-vector form, is that transpose for a positive direction and the same matrix for a negative one.
TEST(TestTransforms, RotateByAQuaternionIsTheEulerBridgeAndTheAxisAngleTranspose) {
    const tdm::rot_sign positive{tdm::rot_dir::positive, tdm::rot_dir::positive, tdm::rot_dir::positive};
    const tdm::rot_sign negative{tdm::rot_dir::negative, tdm::rot_dir::negative, tdm::rot_dir::negative};
    for (tdm::dim_t axis = 0u; axis < 3u; ++axis) {
        for (const float angle : {0.4f, 1.5707964f, 2.6f, -0.9f}) {
            const tdm::fquat q = tdm::rotation_about(axis, tdm::frad{angle});
            float angles[3] = {0.0f, 0.0f, 0.0f};
            angles[axis] = angle;
            const tdm::frad3 euler{tdm::frad{angles[0]}, tdm::frad{angles[1]}, tdm::frad{angles[2]}};
            const tdm::fmat4 byQuat = tdm::rotate(q);
            const tdm::fmat4 byEuler = tdm::rotate(euler, tdm::rot_seq::xyz, positive);
            ASSERT_MAT_NEAR(byQuat, byEuler, 1e-6f);
            const tdm::fmat4 byNegatedEuler = tdm::rotate(-euler, tdm::rot_seq::xyz, negative);
            ASSERT_MAT_NEAR(byQuat, byNegatedEuler, 1e-6f);
            const tdm::fmat4 transposed = tdm::transpose(byQuat);
            ASSERT_EQ(tdm::rotate(tdm::conjugate(q)), transposed);
            float direction[3] = {0.0f, 0.0f, 0.0f};
            direction[axis] = 1.0f;
            const tdm::fvec3 unit{direction[0], direction[1], direction[2]};
            const tdm::fmat4 axisAnglePositive = tdm::rotate(unit, tdm::frad{angle}, tdm::rot_dir::positive);
            const tdm::fmat4 axisAngleNegative = tdm::rotate(unit, tdm::frad{angle}, tdm::rot_dir::negative);
            ASSERT_MAT_NEAR(axisAnglePositive, transposed, 1e-6f);
            ASSERT_MAT_NEAR(axisAngleNegative, byQuat, 1e-6f);
        }
    }
    const tdm::fvec3 axis = tdm::normalize(tdm::fvec3{0.5f, 0.4f, 0.3f});
    const float angle = 0.7853982f;
    const tdm::fvec3 imaginary = axis * std::sin(0.5f * angle);
    const tdm::fquat q{imaginary[0], imaginary[1], imaginary[2], std::cos(0.5f * angle)};
    const tdm::fmat4 byQuat = tdm::rotate(q);
    const tdm::fmat4 transposed = tdm::transpose(byQuat);
    const tdm::fmat4 axisAnglePositive = tdm::rotate(axis, tdm::frad{angle}, tdm::rot_dir::positive);
    const tdm::fmat4 axisAngleNegative = tdm::rotate(axis, tdm::frad{angle}, tdm::rot_dir::negative);
    ASSERT_MAT_NEAR(axisAnglePositive, transposed, 1e-6f);
    ASSERT_MAT_NEAR(axisAngleNegative, byQuat, 1e-6f);
    // The quarter turn about z of the Rotate pin, by quaternion: x goes to +y where the axis-angle form sends it to -y.
    const tdm::fvec4 turned = tdm::fvec4{1.0f, 0.0f, 0.0f, 1.0f} * tdm::rotate(tdm::rotation_about(2u, tdm::frad{1.5707964f}));
    const tdm::fvec4 expected{0.0f, 1.0f, 0.0f, 1.0f};
    ASSERT_VEC_NEAR(turned, expected, 1e-6f);
}

// Singular as inverse judges it: two equal rows whose cofactor determinant rounds to 2^-24 (the 3 * 2^-26 term
// rounds away in two minors) invert as inverse inverts them, the same bits scaled back, not to the zero matrix.
TEST(TestTransforms, AffineInverseOfDependentRowsWhoseDeterminantRoundsNonZeroInvertsAsInverseDoes) {
    const float nudge = 3.0f * std::ldexp(1.0f, -26);
    const tdm::fmat4 m{
        tdm::fvec4{1.0f, 1.0f,  1.0f, 0.0f},
        tdm::fvec4{1.0f, 1.0f,  1.0f, 0.0f},
        tdm::fvec4{1.0f, nudge, 2.0f, 0.0f},
        tdm::fvec4{0.0f, 0.0f,  0.0f, 1.0f}
    };
    const tdm::fmat3 block = m.submat<3, 3>(0u, 0u);
    ASSERT_EQ(tdm::determinant(block), std::ldexp(1.0f, -24));
    ASSERT_NE(tdm::inverse(block), tdm::fmat3{});
    const tdm::fmat4 inverse = tdm::affine::inverse(m);
    ASSERT_NE(inverse, tdm::fmat4{});
    ASSERT_TRUE(identical_bits(inverse, unscaled_affine_inverse(m)));
}

// The affine inverse is the cofactor inverse by namespace: a consumer under a using-directive reaches the cofactor
// inverse unqualified and the affine one as affine::inverse, each unambiguous.
TEST(TestTransforms, AffineInverseIsReachedByItsNamespaceBesideTheCofactorInverse) {
    using namespace tdm;
    const fmat4 m = scale(fvec3{2.0f, 0.5f, 4.0f}) * rotate(rotation_about(1u, frad{0.7f})) * translate(fvec3{1.0f, 2.0f, 3.0f});
    const fmat4 cofactor = inverse(m);
    const fmat4 byRows = affine::inverse(m);
    ASSERT_MAT_NEAR(cofactor, byRows, 1e-6f);
    const fmat4 tiny = scale(fvec3{1e-20f, 1e-20f, 1e-20f});
    ASSERT_EQ(inverse(tiny), fmat4{});
    ASSERT_NE(affine::inverse(tiny), fmat4{});
}

// A pose at a gimbal lock of the source convention converts into every frame and destination convention to angles
// that recompose the conjugated matrix: the signed permutation moves the lock entry exactly, so the destination
// extraction meets it at its own threshold.
TEST(TestTransforms, ConvertRotationOfAGimbalPoseRecomposesInEveryDestinationConvention) {
    const tdm::coord_sys destination_frames[] = {
        tdm::coord_sys{tdm::axis_dir::right, tdm::axis_dir::up,    tdm::axis_dir::back },
        tdm::coord_sys{tdm::axis_dir::right, tdm::axis_dir::front, tdm::axis_dir::up   },
        tdm::coord_sys{tdm::axis_dir::left,  tdm::axis_dir::up,    tdm::axis_dir::front},
        tdm::coord_sys{tdm::axis_dir::up,    tdm::axis_dir::back,  tdm::axis_dir::right}
    };
    const std::vector<tdm::rot_sign> signs = sign_triples();
    const float half_pi = 0.5f * static_cast<float>(tdm::pi());
    const float tolerance = 64.0f * std::numeric_limits<float>::epsilon();
    std::size_t poses = 0ul;
    for (const tdm::frad3& triple : angle_triples()) {
        if (std::fabs(triple[0].value) != half_pi && std::fabs(triple[1].value) != half_pi &&
            std::fabs(triple[2].value) != half_pi) {
            continue;
        }
        ++poses;
        for (const tdm::coord_sys& dst : destination_frames) {
            const tdm::fmat3 c = tdm::change_of_basis<float>(destination_frames[0], dst);
            for (const tdm::rot_seq srcSeq : rotation_sequences) {
                for (const tdm::rot_seq dstSeq : rotation_sequences) {
                    for (const tdm::rot_sign& sign : signs) {
                        const tdm::fmat3 conjugated = tdm::transpose(c) * tdm::euler2mat(triple, srcSeq, sign) * c;
                        const tdm::frad3 e = tdm::convert_rotation(triple, c, srcSeq, sign, dstSeq, sign);
                        ASSERT_TRUE(std::isfinite(e[0].value) && std::isfinite(e[1].value) && std::isfinite(e[2].value))
                            << "pose " << poses << " sequences " << static_cast<int>(srcSeq) << " " << static_cast<int>(dstSeq);
                        const tdm::fmat3 back = tdm::euler2mat(e, dstSeq, sign);
                        float worst = 0.0f;
                        for (tdm::dim_t r = 0u; r < 3u; ++r) {
                            for (tdm::dim_t col = 0u; col < 3u; ++col) {
                                worst = std::fmax(worst, std::fabs(back(r, col) - conjugated(r, col)));
                            }
                        }
                        ASSERT_LE(worst, tolerance)
                            << "pose " << poses << " sequences " << static_cast<int>(srcSeq) << " " << static_cast<int>(dstSeq);
                    }
                }
            }
        }
    }
    ASSERT_GE(poses, 150ul);
}
