// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "tdmtests/Defs.h"
#include "tdmtests/LaneElement.h"

#include "tdm/TDM.h"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <initializer_list>
#include <iterator>
#include <limits>
#include <type_traits>
#include <vector>

namespace {

using Widths = ::testing::Types<lane::lanes<1>, lane::lanes<4>, lane::lanes<8>, lane::lanes<16>>;

constexpr tdm::rot_seq every_sequence[] =
    {tdm::rot_seq::xyz, tdm::rot_seq::xzy, tdm::rot_seq::yxz, tdm::rot_seq::yzx, tdm::rot_seq::zxy, tdm::rot_seq::zyx};

constexpr tdm::coord_sys conversion_frames[] = {
    tdm::coord_sys{tdm::axis_dir::right, tdm::axis_dir::up,    tdm::axis_dir::back },
    tdm::coord_sys{tdm::axis_dir::right, tdm::axis_dir::front, tdm::axis_dir::up   },
    tdm::coord_sys{tdm::axis_dir::left,  tdm::axis_dir::up,    tdm::axis_dir::front},
    tdm::coord_sys{tdm::axis_dir::up,    tdm::axis_dir::back,  tdm::axis_dir::right}
};
constexpr tdm::rot_sign mixed_signs{tdm::rot_dir::negative, tdm::rot_dir::positive, tdm::rot_dir::negative};

std::vector<tdm::rot_sign> sign_combinations() {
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

// Vectors: a grid over [-2, 2] with the axes, zeros and random triples.
std::vector<tdm::fvec3> vectors() {
    std::vector<tdm::fvec3> all;
    for (int i = -2; i <= 2; ++i) {
        for (int j = -2; j <= 2; ++j) {
            for (int k = -2; k <= 2; ++k) {
                all.push_back(tdm::fvec3{static_cast<float>(i) * 0.75f, static_cast<float>(j) * 0.5f, static_cast<float>(k)});
            }
        }
    }
    split_mix32 rng{19u};
    for (int n = 0; n < 2000; ++n) {
        all.push_back(tdm::fvec3{rng.signed_unit() * 3.0f, rng.signed_unit() * 3.0f, rng.signed_unit() * 3.0f});
    }
    return all;
}

// Scalars a vector scales by: random ones, the zeros, the extremes of the range and the non-finite values.
std::vector<float> magnitudes() {
    std::vector<float> all;
    split_mix32 rng{29u};
    for (int n = 0; n < 500; ++n) {
        all.push_back(rng.signed_unit() * 4.0f);
    }
    const float specials[] = {0.0f,
                              -0.0f,
                              1.0f,
                              -1.0f,
                              2.0f,
                              0.5f,
                              1e30f,
                              -1e30f,
                              1e-30f,
                              3.0e38f,
                              1e-40f,
                              std::numeric_limits<float>::infinity(),
                              -std::numeric_limits<float>::infinity(),
                              std::numeric_limits<float>::quiet_NaN()};
    all.insert(all.end(), std::begin(specials), std::end(specials));
    return all;
}

// The quaternions and the vectors with non-finite, ceiling and subnormal ones among them, for the primitives whose
// lane form selects on a comparison a NaN or an infinity enters.
std::vector<tdm::fquat> quaternions_with_specials() {
    std::vector<tdm::fquat> all = quaternions();
    const float infinity = std::numeric_limits<float>::infinity();
    const float nan = std::numeric_limits<float>::quiet_NaN();
    all.push_back(tdm::fquat{infinity, 0.0f, 0.0f, 1.0f});
    all.push_back(tdm::fquat{0.0f, -infinity, infinity, 0.0f});
    all.push_back(tdm::fquat{nan, 0.5f, 0.0f, 0.5f});
    all.push_back(tdm::fquat{0.0f, 0.0f, 0.0f, nan});
    all.push_back(tdm::fquat{3.0e38f, -3.0e38f, 3.0e38f, 3.0e38f});
    all.push_back(tdm::fquat{1e-40f, 0.0f, 2e-40f, 0.0f});
    all.push_back(tdm::fquat{1e-39f, 1e-39f, 1e-39f, 1e-39f});
    all.push_back(tdm::fquat{1e-20f, -2e-20f, 0.0f, 3e-20f});
    return all;
}

std::vector<tdm::fvec3> vectors_with_specials() {
    std::vector<tdm::fvec3> all = vectors();
    const float infinity = std::numeric_limits<float>::infinity();
    const float nan = std::numeric_limits<float>::quiet_NaN();
    all.push_back(tdm::fvec3{infinity, 0.0f, 1.0f});
    all.push_back(tdm::fvec3{0.0f, -infinity, infinity});
    all.push_back(tdm::fvec3{nan, 0.5f, 0.5f});
    all.push_back(tdm::fvec3{3.0e38f, -3.0e38f, 3.0e38f});
    all.push_back(tdm::fvec3{1e-40f, 0.0f, 2e-40f});
    all.push_back(tdm::fvec3{1e-39f, 1e-39f, 1e-39f});
    all.push_back(tdm::fvec3{1e-20f, -2e-20f, 3e-20f});
    return all;
}

// The mask bit of the input at `index`, two of every three set, so a lane vector's mask mixes within a width.
bool mask_bit(std::size_t index) {
    return (index % 3ul) != 0ul;
}

// Matrices: rotation matrices of the triples, scaled and sheared variants, singular ones and random entries.
std::vector<tdm::fmat3> matrices() {
    std::vector<tdm::fmat3> all;
    const tdm::rot_sign positive{tdm::rot_dir::positive, tdm::rot_dir::positive, tdm::rot_dir::positive};
    const std::vector<tdm::frad3> triples = euler_triples();
    for (std::size_t i = 0ul; i < triples.size(); i += 7ul) {
        all.push_back(tdm::euler2mat<float>(triples[i], tdm::rot_seq::xyz, positive));
    }
    split_mix32 rng{23u};
    for (int n = 0; n < 1500; ++n) {
        tdm::fmat3 m;
        for (tdm::dim_t r = 0u; r < 3u; ++r) {
            for (tdm::dim_t c = 0u; c < 3u; ++c) {
                m(r, c) = rng.signed_unit() * 2.0f;
            }
        }
        all.push_back(m);
    }
    all.push_back(tdm::fmat3{});
    all.push_back(tdm::fmat3::identity());
    all.push_back(tdm::fmat3{1.0f, 2.0f, 3.0f, 2.0f, 4.0f, 6.0f, 0.5f, -1.0f, 2.0f});
    return all;
}

template<typename TLanes>
tdm::rad3<TLanes> gather(const std::vector<tdm::frad3>& all, std::size_t first) {
    tdm::rad3<TLanes> e;
    for (std::size_t i = 0ul; i < width<TLanes>(); ++i) {
        const tdm::frad3& s = all[(first + i) % all.size()];
        for (std::size_t c = 0ul; c < 3ul; ++c) {
            e[c].value.v[i] = s[c].value;
        }
    }
    return e;
}

template<typename TLanes>
tdm::vec3<TLanes> gather(const std::vector<tdm::fvec3>& all, std::size_t first) {
    tdm::vec3<TLanes> v;
    for (std::size_t i = 0ul; i < width<TLanes>(); ++i) {
        const tdm::fvec3& s = all[(first + i) % all.size()];
        for (std::size_t c = 0ul; c < 3ul; ++c) {
            v[c].v[i] = s[c];
        }
    }
    return v;
}

template<typename TLanes>
tdm::mat3<TLanes> gather(const std::vector<tdm::fmat3>& all, std::size_t first) {
    tdm::mat3<TLanes> m;
    for (std::size_t i = 0ul; i < width<TLanes>(); ++i) {
        const tdm::fmat3& s = all[(first + i) % all.size()];
        for (tdm::dim_t r = 0u; r < 3u; ++r) {
            for (tdm::dim_t c = 0u; c < 3u; ++c) {
                m(r, c).v[i] = s(r, c);
            }
        }
    }
    return m;
}

template<typename TLanes>
TLanes gather(const std::vector<float>& all, std::size_t first) {
    TLanes s;
    for (std::size_t i = 0ul; i < width<TLanes>(); ++i) {
        s.v[i] = all[(first + i) % all.size()];
    }
    return s;
}

template<typename TLanes>
TLanes mask_of(std::size_t first) {
    bool bits[width<TLanes>()];
    for (std::size_t i = 0ul; i < width<TLanes>(); ++i) {
        bits[i] = mask_bit(first + i);
    }
    return TLanes::mask(bits);
}

template<typename TLanes>
tdm::frad3 element(const tdm::rad3<TLanes>& e, std::size_t i) {
    return tdm::frad3{tdm::frad{e[0].value.v[i]}, tdm::frad{e[1].value.v[i]}, tdm::frad{e[2].value.v[i]}};
}

template<typename TLanes>
tdm::fvec3 element(const tdm::vec3<TLanes>& v, std::size_t i) {
    return tdm::fvec3{v[0].v[i], v[1].v[i], v[2].v[i]};
}

template<typename TLanes>
tdm::fmat3 element(const tdm::mat3<TLanes>& m, std::size_t i) {
    tdm::fmat3 out;
    for (tdm::dim_t r = 0u; r < 3u; ++r) {
        for (tdm::dim_t c = 0u; c < 3u; ++c) {
            out(r, c) = m(r, c).v[i];
        }
    }
    return out;
}

template<typename TLanes>
tdm::fmat4 element(const tdm::mat4<TLanes>& m, std::size_t i) {
    tdm::fmat4 out;
    for (tdm::dim_t r = 0u; r < 4u; ++r) {
        for (tdm::dim_t c = 0u; c < 4u; ++c) {
            out(r, c) = m(r, c).v[i];
        }
    }
    return out;
}

::testing::AssertionResult same_angles(const tdm::frad3& a, const tdm::frad3& b) {
    if (same_bits(a[0].value, b[0].value) && same_bits(a[1].value, b[1].value) && same_bits(a[2].value, b[2].value)) {
        return ::testing::AssertionSuccess();
    }
    return ::testing::AssertionFailure() << "(" << a[0].value << ", " << a[1].value << ", " << a[2].value << ") vs ("
                                         << b[0].value << ", " << b[1].value << ", " << b[2].value << ")";
}

::testing::AssertionResult same_vec(const tdm::fvec3& a, const tdm::fvec3& b) {
    if (same_bits(a[0], b[0]) && same_bits(a[1], b[1]) && same_bits(a[2], b[2])) {
        return ::testing::AssertionSuccess();
    }
    return ::testing::AssertionFailure() << "(" << a[0] << ", " << a[1] << ", " << a[2] << ") vs (" << b[0] << ", " << b[1]
                                         << ", " << b[2] << ")";
}

template<tdm::dim_t R, tdm::dim_t C>
::testing::AssertionResult same_mat(const tdm::mat<R, C, float>& a, const tdm::mat<R, C, float>& b) {
    for (tdm::dim_t r = 0u; r < R; ++r) {
        for (tdm::dim_t c = 0u; c < C; ++c) {
            if (!same_bits(a(r, c), b(r, c))) {
                return ::testing::AssertionFailure() << "(" << r << ", " << c << "): " << a(r, c) << " vs " << b(r, c);
            }
        }
    }
    return ::testing::AssertionSuccess();
}

template<typename TLanes>
struct VectorElementTest : ::testing::Test {};

TYPED_TEST_SUITE(VectorElementTest, Widths, );

TYPED_TEST(VectorElementTest, QuaternionToEulerIsTheScalarsPerElementInEverySequenceAndSign) {
    using Lanes = TypeParam;
    constexpr std::size_t N = width<Lanes>();
    const std::vector<tdm::fquat> all = quaternions();
    for (const tdm::rot_seq sequence : every_sequence) {
        for (const tdm::rot_sign& signs : sign_combinations()) {
            for (std::size_t first = 0ul; first < all.size(); first += N) {
                const tdm::rad3<Lanes> e = gather<Lanes>(all, first).euler(sequence, signs);
                for (std::size_t i = 0ul; i < N; ++i) {
                    const tdm::fquat& q = all[(first + i) % all.size()];
                    ASSERT_TRUE(same_angles(element(e, i), q.euler(sequence, signs)))
                        << "sequence " << static_cast<int>(sequence) << " quaternion " << (first + i);
                }
            }
        }
    }
}

TYPED_TEST(VectorElementTest, EulerToQuaternionIsTheScalarsPerElementInEverySequenceAndSign) {
    using Lanes = TypeParam;
    constexpr std::size_t N = width<Lanes>();
    const std::vector<tdm::frad3> all = euler_triples();
    for (const tdm::rot_seq sequence : every_sequence) {
        for (const tdm::rot_sign& signs : sign_combinations()) {
            for (std::size_t first = 0ul; first < all.size(); first += N) {
                const tdm::quat<Lanes> q{gather<Lanes>(all, first), sequence, signs};
                for (std::size_t i = 0ul; i < N; ++i) {
                    const tdm::frad3& e = all[(first + i) % all.size()];
                    ASSERT_TRUE(same_quat(element(q, i), tdm::fquat{e, sequence, signs}))
                        << "sequence " << static_cast<int>(sequence) << " triple " << (first + i);
                }
            }
        }
    }
}

TYPED_TEST(VectorElementTest, QuaternionAlgebraIsTheScalarsPerElement) {
    using Lanes = TypeParam;
    constexpr std::size_t N = width<Lanes>();
    const std::vector<tdm::fquat> all = quaternions();
    const float fractions[] = {0.0f, 0.25f, 0.5f, 1.0f};
    for (std::size_t first = 0ul; first + N < all.size(); first += N) {
        const tdm::quat<Lanes> a = gather<Lanes>(all, first);
        const tdm::quat<Lanes> b = gather<Lanes>(all, first + 1ul);
        const tdm::quat<Lanes> product = a * b;
        const tdm::quat<Lanes> sum = a + b;
        const tdm::quat<Lanes> difference = a - b;
        const Lanes dotted = tdm::dot(a, b);
        const Lanes length = tdm::length(a);
        const tdm::quat<Lanes> unit = tdm::normalize(a);
        const tdm::quat<Lanes> negated = tdm::negate(a);
        const tdm::quat<Lanes> conjugated = tdm::conjugate(a);
        const tdm::quat<Lanes> inverted = tdm::inverse(a);
        const tdm::quat<Lanes> selected = tdm::select(mask_of<Lanes>(first), a, b);
        for (std::size_t i = 0ul; i < N; ++i) {
            const tdm::fquat& l = all[first + i];
            const tdm::fquat& r = all[first + i + 1ul];
            ASSERT_TRUE(same_quat(element(product, i), l * r)) << first + i;
            ASSERT_TRUE(same_quat(element(sum, i), l + r)) << first + i;
            ASSERT_TRUE(same_quat(element(difference, i), l - r)) << first + i;
            ASSERT_TRUE(same_bits(dotted.v[i], tdm::dot(l, r))) << first + i;
            ASSERT_TRUE(same_bits(length.v[i], tdm::length(l))) << first + i;
            ASSERT_TRUE(same_quat(element(unit, i), tdm::normalize(l))) << first + i;
            ASSERT_TRUE(same_quat(element(negated, i), tdm::negate(l))) << first + i;
            ASSERT_TRUE(same_quat(element(conjugated, i), tdm::conjugate(l))) << first + i;
            ASSERT_TRUE(same_quat(element(inverted, i), tdm::inverse(l))) << first + i;
            ASSERT_TRUE(same_quat(element(selected, i), tdm::select(mask_bit(first + i), l, r))) << first + i;
        }
        for (const float fraction : fractions) {
            const tdm::quat<Lanes> lerped = tdm::lerp(a, b, Lanes{fraction});
            const tdm::quat<Lanes> slerped = tdm::slerp(tdm::normalize(a), tdm::normalize(b), Lanes{fraction});
            const tdm::quat<Lanes> arced =
                tdm::slerp<tdm::arc_policy::given>(tdm::normalize(a), tdm::normalize(b), Lanes{fraction});
            for (std::size_t i = 0ul; i < N; ++i) {
                const tdm::fquat& l = all[first + i];
                const tdm::fquat& r = all[first + i + 1ul];
                ASSERT_TRUE(same_quat(element(lerped, i), tdm::lerp(l, r, fraction))) << first + i << " " << fraction;
                ASSERT_TRUE(same_quat(element(slerped, i), tdm::slerp(tdm::normalize(l), tdm::normalize(r), fraction)))
                    << first + i << " " << fraction;
                ASSERT_TRUE(same_quat(element(arced, i),
                                      tdm::slerp<tdm::arc_policy::given>(tdm::normalize(l), tdm::normalize(r), fraction)))
                    << first + i << " " << fraction;
            }
        }
    }
}

TYPED_TEST(VectorElementTest, VectorAlgebraIsTheScalarsPerElement) {
    using Lanes = TypeParam;
    constexpr std::size_t N = width<Lanes>();
    const std::vector<tdm::fvec3> all = vectors();
    const std::vector<float> scalars = magnitudes();
    for (std::size_t first = 0ul; first + N < all.size(); first += N) {
        const tdm::vec3<Lanes> a = gather<Lanes>(all, first);
        const tdm::vec3<Lanes> b = gather<Lanes>(all, first + 1ul);
        const Lanes s = gather<Lanes>(scalars, first);
        const tdm::vec3<Lanes> crossed = tdm::cross(a, b);
        const Lanes dotted = tdm::dot(a, b);
        const tdm::vec3<Lanes> negated = tdm::negate(a);
        const Lanes length = tdm::length(a);
        const tdm::vec3<Lanes> unit = tdm::normalize(a);
        const tdm::vec3<Lanes> sum = a + b;
        const tdm::vec3<Lanes> product = a * b;
        const tdm::vec3<Lanes> scaled = a * s;
        const tdm::vec3<Lanes> scaledLeft = s * a;
        const tdm::vec3<Lanes> divided = a / s;
        const tdm::vec3<Lanes> dividedLeft = s / a;
        tdm::vec3<Lanes> scaledInPlace = a;
        scaledInPlace *= s;
        tdm::vec3<Lanes> dividedInPlace = a;
        dividedInPlace /= s;
        const tdm::vec3<Lanes> selected = tdm::select(mask_of<Lanes>(first), a, b);
        for (std::size_t i = 0ul; i < N; ++i) {
            const tdm::fvec3& l = all[first + i];
            const tdm::fvec3& r = all[first + i + 1ul];
            const float f = scalars[(first + i) % scalars.size()];
            ASSERT_TRUE(same_vec(element(crossed, i), tdm::cross(l, r))) << first + i;
            ASSERT_TRUE(same_bits(dotted.v[i], tdm::dot(l, r))) << first + i;
            ASSERT_TRUE(same_vec(element(negated, i), tdm::negate(l))) << first + i;
            ASSERT_TRUE(same_bits(length.v[i], tdm::length(l))) << first + i;
            ASSERT_TRUE(same_vec(element(unit, i), tdm::normalize(l))) << first + i;
            ASSERT_TRUE(same_vec(element(sum, i), l + r)) << first + i;
            ASSERT_TRUE(same_vec(element(product, i), l * r)) << first + i;
            ASSERT_TRUE(same_vec(element(scaled, i), l * f)) << first + i << " by " << f;
            ASSERT_TRUE(same_vec(element(scaledLeft, i), f * l)) << first + i << " by " << f;
            ASSERT_TRUE(same_vec(element(divided, i), l / f)) << first + i << " by " << f;
            ASSERT_TRUE(same_vec(element(dividedLeft, i), f / l)) << first + i << " by " << f;
            tdm::fvec3 scalarScaledInPlace = l;
            scalarScaledInPlace *= f;
            tdm::fvec3 scalarDividedInPlace = l;
            scalarDividedInPlace /= f;
            ASSERT_TRUE(same_vec(element(scaledInPlace, i), scalarScaledInPlace)) << first + i << " by " << f;
            ASSERT_TRUE(same_vec(element(dividedInPlace, i), scalarDividedInPlace)) << first + i << " by " << f;
            ASSERT_TRUE(same_vec(element(selected, i), tdm::select(mask_bit(first + i), l, r))) << first + i;
        }
    }
}

TYPED_TEST(VectorElementTest, VectorRotationIsTheScalarsPerElement) {
    using Lanes = TypeParam;
    constexpr std::size_t N = width<Lanes>();
    const std::vector<tdm::fquat> rotations = quaternions_with_specials();
    const std::vector<tdm::fvec3> points = vectors_with_specials();
    for (std::size_t first = 0ul; first < rotations.size(); first += N) {
        const tdm::quat<Lanes> q = gather<Lanes>(rotations, first);
        const tdm::vec3<Lanes> v = gather<Lanes>(points, first);
        const tdm::vec3<Lanes> rotated = tdm::rotate(v, q);
        for (std::size_t i = 0ul; i < N; ++i) {
            const tdm::fquat& r = rotations[(first + i) % rotations.size()];
            const tdm::fvec3& p = points[(first + i) % points.size()];
            ASSERT_TRUE(same_vec(element(rotated, i), tdm::rotate(p, r))) << first + i;
        }
    }
}

TYPED_TEST(VectorElementTest, NormalizeWithAFallbackIsTheScalarsPerElementOverSpecials) {
    using Lanes = TypeParam;
    constexpr std::size_t N = width<Lanes>();
    std::vector<tdm::fquat> records = quaternions_with_specials();
    records.push_back(tdm::fquat{0.0f, 0.0f, 0.0f, 0.0f});
    records.push_back(tdm::fquat{-0.0f, 0.0f, -0.0f, -0.0f});
    records.push_back(tdm::fquat{1e-23f, -1e-23f, 1e-23f, 1e-23f});
    records.push_back(tdm::fquat{0.0f, 0.0f, 4e-23f, 0.0f});
    for (std::size_t first = 0ul; first < records.size(); first += N) {
        const tdm::quat<Lanes> q = gather<Lanes>(records, first);
        const tdm::quat<Lanes> fallback = gather<Lanes>(records, first + 3ul);
        const tdm::quat<Lanes> guarded = tdm::normalize(q, fallback);
        const tdm::quat<Lanes> unit = tdm::normalize(q);
        for (std::size_t i = 0ul; i < N; ++i) {
            const tdm::fquat& r = records[(first + i) % records.size()];
            const tdm::fquat& f = records[(first + i + 3ul) % records.size()];
            ASSERT_TRUE(same_quat(element(guarded, i), tdm::normalize(r, f))) << first + i;
            ASSERT_TRUE(same_quat(element(guarded, i), (r.length2() == 0.0f) ? f : element(unit, i))) << first + i;
        }
    }
}

TYPED_TEST(VectorElementTest, SelectionAndTheGivenArcAreTheScalarsPerElementOverSpecials) {
    using Lanes = TypeParam;
    constexpr std::size_t N = width<Lanes>();
    const std::vector<tdm::fquat> rotations = quaternions_with_specials();
    const std::vector<tdm::fvec3> points = vectors_with_specials();
    const float fractions[] = {0.0f, 0.5f, 1.0f};
    for (std::size_t first = 0ul; first < rotations.size(); first += N) {
        const tdm::quat<Lanes> a = gather<Lanes>(rotations, first);
        const tdm::quat<Lanes> b = gather<Lanes>(rotations, first + 1ul);
        const tdm::vec3<Lanes> p = gather<Lanes>(points, first);
        const tdm::vec3<Lanes> r = gather<Lanes>(points, first + 1ul);
        const Lanes m = mask_of<Lanes>(first);
        const tdm::quat<Lanes> selected = tdm::select(m, a, b);
        const tdm::vec3<Lanes> selectedPoint = tdm::select(m, p, r);
        for (std::size_t i = 0ul; i < N; ++i) {
            const tdm::fquat& l = rotations[(first + i) % rotations.size()];
            const tdm::fquat& s = rotations[(first + i + 1ul) % rotations.size()];
            const tdm::fvec3& u = points[(first + i) % points.size()];
            const tdm::fvec3& w = points[(first + i + 1ul) % points.size()];
            ASSERT_TRUE(same_quat(element(selected, i), tdm::select(mask_bit(first + i), l, s))) << first + i;
            ASSERT_TRUE(same_vec(element(selectedPoint, i), tdm::select(mask_bit(first + i), u, w))) << first + i;
        }
        for (const float fraction : fractions) {
            const tdm::quat<Lanes> arced = tdm::slerp<tdm::arc_policy::given>(a, b, Lanes{fraction});
            for (std::size_t i = 0ul; i < N; ++i) {
                const tdm::fquat& l = rotations[(first + i) % rotations.size()];
                const tdm::fquat& s = rotations[(first + i + 1ul) % rotations.size()];
                ASSERT_TRUE(same_quat(element(arced, i), tdm::slerp<tdm::arc_policy::given>(l, s, fraction)))
                    << first + i << " " << fraction;
            }
            // A lane with no chord, against itself and against its antipode, beside its neighbours.
            const tdm::quat<Lanes> still = tdm::slerp<tdm::arc_policy::given>(a, a, Lanes{fraction});
            const tdm::quat<Lanes> back = tdm::slerp<tdm::arc_policy::given>(a, -a, Lanes{fraction});
            for (std::size_t i = 0ul; i < N; ++i) {
                const tdm::fquat& l = rotations[(first + i) % rotations.size()];
                ASSERT_TRUE(same_quat(element(still, i), tdm::slerp<tdm::arc_policy::given>(l, l, fraction)))
                    << first + i << " " << fraction;
                ASSERT_TRUE(same_quat(element(back, i), tdm::slerp<tdm::arc_policy::given>(l, -l, fraction)))
                    << first + i << " " << fraction;
            }
        }
    }
}

// Records at every scale, those whose squared length leaves the normal range included: under either scale policy the
// form over a vector element and the scalar form agree to the bit, on both of `any`'s arms and across its thresholds.
template<tdm::scale_policy P, typename Lanes>
void normalization_is_the_scalars(const std::vector<tdm::fquat>& records,
                                  const std::vector<tdm::fvec3>& vectorRecords,
                                  float scale) {
    constexpr std::size_t N = width<Lanes>();
    for (std::size_t first = 0ul; first < records.size(); first += N) {
        const tdm::quat<Lanes> unit = tdm::normalize<P>(gather<Lanes>(records, first));
        const tdm::vec3<Lanes> unitVector = tdm::normalize<P>(gather<Lanes>(vectorRecords, first));
        for (std::size_t i = 0ul; i < N; ++i) {
            const std::size_t index = (first + i) % records.size();
            ASSERT_TRUE(same_quat(element(unit, i), tdm::normalize<P>(records[index])))
                << scale << " " << index << " " << static_cast<int>(P);
            ASSERT_TRUE(same_vec(element(unitVector, i), tdm::normalize<P>(vectorRecords[index])))
                << scale << " " << index << " " << static_cast<int>(P);
        }
    }
}

TYPED_TEST(VectorElementTest, NormalizationAtEveryScaleIsTheScalarsPerElement) {
    using Lanes = TypeParam;
    const std::vector<tdm::fquat> all = quaternions_with_specials();
    const float scales[] = {1.0f,
                            std::ldexp(1.0f, 100),
                            std::ldexp(1.0f, -100),
                            1e30f,
                            1e-30f,
                            3.0e38f,
                            1e-40f,
                            std::ldexp(1.0f, -63),
                            std::ldexp(1.0f, 63),
                            std::sqrt(std::numeric_limits<float>::min()),
                            std::sqrt(std::numeric_limits<float>::max())};
    for (const float scale : scales) {
        std::vector<tdm::fquat> records;
        std::vector<tdm::fvec3> vectorRecords;
        for (const tdm::fquat& q : all) {
            records.push_back(q * scale);
            vectorRecords.push_back(tdm::fvec3{q.x, q.y, q.z} * scale);
        }
        ASSERT_NO_FATAL_FAILURE((normalization_is_the_scalars<tdm::scale_policy::normal, Lanes>(records, vectorRecords, scale)));
        ASSERT_NO_FATAL_FAILURE((normalization_is_the_scalars<tdm::scale_policy::any, Lanes>(records, vectorRecords, scale)));
    }
}

TYPED_TEST(VectorElementTest, MatrixAlgebraIsTheScalarsPerElement) {
    using Lanes = TypeParam;
    constexpr std::size_t N = width<Lanes>();
    const std::vector<tdm::fmat3> all = matrices();
    const std::vector<tdm::fvec3> points = vectors();
    for (std::size_t first = 0ul; first + N < all.size(); first += N) {
        const tdm::mat3<Lanes> a = gather<Lanes>(all, first);
        const tdm::mat3<Lanes> b = gather<Lanes>(all, first + 1ul);
        const tdm::vec3<Lanes> p = gather<Lanes>(points, first);
        const tdm::mat3<Lanes> product = a * b;
        const tdm::vec3<Lanes> rowProduct = p * a;
        const tdm::vec3<Lanes> columnProduct = a * p;
        const tdm::mat3<Lanes> transposed = tdm::transpose(a);
        const Lanes determinant = tdm::determinant(a);
        const Lanes trace = tdm::trace(a);
        const tdm::mat3<Lanes> inverted = tdm::inverse(a);
        const tdm::mat3<Lanes> negated = tdm::negate(a);
        for (std::size_t i = 0ul; i < N; ++i) {
            const tdm::fmat3& l = all[first + i];
            const tdm::fmat3& r = all[first + i + 1ul];
            const tdm::fvec3& v = points[(first + i) % points.size()];
            ASSERT_TRUE(same_mat(element(product, i), l * r)) << first + i;
            ASSERT_TRUE(same_vec(element(rowProduct, i), v * l)) << first + i;
            ASSERT_TRUE(same_vec(element(columnProduct, i), l * v)) << first + i;
            ASSERT_TRUE(same_mat(element(transposed, i), tdm::transpose(l))) << first + i;
            ASSERT_TRUE(same_bits(determinant.v[i], tdm::determinant(l))) << first + i;
            ASSERT_TRUE(same_bits(trace.v[i], tdm::trace(l))) << first + i;
            ASSERT_TRUE(same_mat(element(inverted, i), tdm::inverse(l))) << first + i;
            ASSERT_TRUE(same_mat(element(negated, i), tdm::negate(l))) << first + i;
        }
    }
}

TYPED_TEST(VectorElementTest, TransformsAreTheScalarsPerElement) {
    using Lanes = TypeParam;
    constexpr std::size_t N = width<Lanes>();
    const std::vector<tdm::frad3> triples = euler_triples();
    const std::vector<tdm::fvec3> axes = vectors();
    for (std::size_t first = 0ul; first + N < axes.size(); first += N) {
        const tdm::vec3<Lanes> axis = gather<Lanes>(axes, first);
        const tdm::rad3<Lanes> angles = gather<Lanes>(triples, first);
        const tdm::vec3<Lanes> factors = gather<Lanes>(axes, first + 1ul);
        const tdm::mat4<Lanes> aboutAxis = tdm::rotate(axis, angles[0], tdm::rot_dir::negative);
        const tdm::mat4<Lanes> byAngles = tdm::rotate(angles, tdm::rot_seq::yzx, mixed_signs);
        const tdm::mat3<Lanes> scaled = tdm::affine::scale(factors);
        const tdm::mat4<Lanes> scaledProjective = tdm::scale(factors);
        const tdm::mat4<Lanes> translated = tdm::translate(factors);
        const tdm::mat3<Lanes> fromEuler = tdm::euler2mat(angles, tdm::rot_seq::zxy, mixed_signs);
        const tdm::rad3<Lanes> backToEuler = tdm::mat2euler(fromEuler, tdm::rot_seq::zxy, mixed_signs);
        for (std::size_t i = 0ul; i < N; ++i) {
            const tdm::fvec3& v = axes[first + i];
            const tdm::frad3& e = triples[(first + i) % triples.size()];
            const tdm::fvec3& f = axes[first + i + 1ul];
            if (v[0] != 0.0f || v[1] != 0.0f || v[2] != 0.0f) {
                ASSERT_TRUE(same_mat(element(aboutAxis, i), tdm::rotate(v, e[0], tdm::rot_dir::negative))) << first + i;
            }
            ASSERT_TRUE(same_mat(element(byAngles, i), tdm::rotate(e, tdm::rot_seq::yzx, mixed_signs))) << first + i;
            ASSERT_TRUE(same_mat(element(scaled, i), tdm::affine::scale(f))) << first + i;
            ASSERT_TRUE(same_mat(element(scaledProjective, i), tdm::scale(f))) << first + i;
            ASSERT_TRUE(same_mat(element(translated, i), tdm::translate(f))) << first + i;
            ASSERT_TRUE(same_mat(element(fromEuler, i), tdm::euler2mat(e, tdm::rot_seq::zxy, mixed_signs))) << first + i;
            ASSERT_TRUE(
                same_angles(element(backToEuler, i),
                            tdm::mat2euler(tdm::euler2mat(e, tdm::rot_seq::zxy, mixed_signs), tdm::rot_seq::zxy, mixed_signs)))
                << first + i;
        }
    }
}

TYPED_TEST(VectorElementTest, RotationMatrixConversionsAreTheScalarsPerElement) {
    using Lanes = TypeParam;
    constexpr std::size_t N = width<Lanes>();
    const std::vector<tdm::fquat> all = quaternions();
    std::vector<tdm::fmat3> every = matrices();
    const float infinity = std::numeric_limits<float>::infinity();
    const float nan = std::numeric_limits<float>::quiet_NaN();
    every.push_back(tdm::fmat3::diagonal(infinity, -infinity, infinity));
    every.push_back(tdm::fmat3::diagonal(nan, 1.0f, 1.0f));
    every.push_back(tdm::fmat3{
        tdm::fvec3{1.0f, nan,  0.0f},
        tdm::fvec3{0.0f, 1.0f, 0.0f},
        tdm::fvec3{0.0f, 0.0f, 1.0f}
    });
    every.push_back(tdm::fmat3{
        tdm::fvec3{-1.0f, 0.0f,     0.0f},
        tdm::fvec3{0.0f,  -1.0f,    0.0f},
        tdm::fvec3{0.0f,  infinity, 1.0f}
    });
    for (std::size_t first = 0ul; first < all.size(); first += N) {
        const tdm::quat<Lanes> q = gather<Lanes>(all, first);
        const tdm::mat3<Lanes> m = tdm::quat2mat(q);
        const tdm::mat4<Lanes> embedded = tdm::rotate(q);
        const tdm::quat<Lanes> back = tdm::mat2quat(m);
        for (std::size_t i = 0ul; i < N; ++i) {
            const tdm::fquat& s = all[(first + i) % all.size()];
            ASSERT_TRUE(same_mat(element(m, i), tdm::quat2mat(s))) << first + i;
            ASSERT_TRUE(same_mat(element(embedded, i), tdm::rotate(s))) << first + i;
            ASSERT_TRUE(same_quat(element(back, i), tdm::mat2quat(tdm::quat2mat(s)))) << first + i;
        }
    }
    // Every matrix, a rotation or not, non-finite entries included: the arm the selecting form takes and the radicand
    // it roots are the scalar form's.
    for (std::size_t first = 0ul; first < every.size(); first += N) {
        const tdm::mat3<Lanes> m = gather<Lanes>(every, first);
        const tdm::quat<Lanes> q = tdm::mat2quat(m);
        for (std::size_t i = 0ul; i < N; ++i) {
            ASSERT_TRUE(same_quat(element(q, i), tdm::mat2quat(every[(first + i) % every.size()]))) << first + i;
        }
    }
}

TYPED_TEST(VectorElementTest, CoordinateSystemConversionsAreTheScalarsPerElement) {
    using Lanes = TypeParam;
    constexpr std::size_t N = width<Lanes>();
    const std::vector<tdm::frad3> all = euler_triples();
    const std::vector<tdm::fvec3> points = vectors();
    const tdm::rot_sign flipped{tdm::rot_dir::positive, tdm::rot_dir::negative, tdm::rot_dir::positive};
    for (const tdm::coord_sys& src : conversion_frames) {
        for (const tdm::coord_sys& dst : conversion_frames) {
            const tdm::fmat3 c = tdm::change_of_basis<float>(src, dst);
            const tdm::mat3<Lanes> wide = tdm::change_of_basis<Lanes>(src, dst);
            for (std::size_t i = 0ul; i < N; ++i) {
                ASSERT_TRUE(same_mat(element(wide, i), c));
            }
            for (std::size_t first = 0ul; first + N < points.size(); first += 64ul) {
                const tdm::vec3<Lanes> p = gather<Lanes>(points, first);
                const tdm::vec3<Lanes> position = tdm::convert_position(p, wide);
                const tdm::vec3<Lanes> direction = tdm::convert_direction(p, wide);
                const tdm::vec3<Lanes> raw = tdm::convert_direction(p, wide, false);
                const tdm::vec3<Lanes> preserved = tdm::convert_scale(p, wide, tdm::sign_policy::preserve);
                const tdm::vec3<Lanes> discarded = tdm::convert_scale(p, wide, tdm::sign_policy::discard);
                for (std::size_t i = 0ul; i < N; ++i) {
                    const tdm::fvec3& v = points[first + i];
                    ASSERT_TRUE(same_vec(element(position, i), tdm::convert_position(v, c))) << first + i;
                    if (v[0] != 0.0f || v[1] != 0.0f || v[2] != 0.0f) {
                        ASSERT_TRUE(same_vec(element(direction, i), tdm::convert_direction(v, c))) << first + i;
                    }
                    ASSERT_TRUE(same_vec(element(raw, i), tdm::convert_direction(v, c, false))) << first + i;
                    ASSERT_TRUE(same_vec(element(preserved, i), tdm::convert_scale(v, c, tdm::sign_policy::preserve)))
                        << first + i;
                    ASSERT_TRUE(same_vec(element(discarded, i), tdm::convert_scale(v, c, tdm::sign_policy::discard)))
                        << first + i;
                }
            }
            for (const tdm::rot_seq srcSeq : every_sequence) {
                for (const tdm::rot_seq dstSeq : every_sequence) {
                    for (std::size_t first = 0ul; first < all.size(); first += 64ul) {
                        const tdm::rad3<Lanes> converted =
                            tdm::convert_rotation(gather<Lanes>(all, first), wide, srcSeq, mixed_signs, dstSeq, flipped);
                        for (std::size_t i = 0ul; i < N; ++i) {
                            const tdm::frad3& e = all[(first + i) % all.size()];
                            ASSERT_TRUE(same_angles(element(converted, i),
                                                    tdm::convert_rotation(e, c, srcSeq, mixed_signs, dstSeq, flipped)))
                                << "sequences " << static_cast<int>(srcSeq) << " to " << static_cast<int>(dstSeq) << " triple "
                                << (first + i);
                        }
                    }
                }
            }
        }
    }
}

TYPED_TEST(VectorElementTest, BasisMapRemapsAreTheScalarsPerElement) {
    using Lanes = TypeParam;
    constexpr std::size_t N = width<Lanes>();
    const std::vector<tdm::frad3> all = euler_triples();
    const std::vector<tdm::fvec3> points = vectors();
    const std::vector<tdm::fquat> rotations = quaternions();
    for (const tdm::coord_sys& src : conversion_frames) {
        for (const tdm::coord_sys& dst : conversion_frames) {
            for (const tdm::rot_seq srcSeq : every_sequence) {
                const tdm::rot_seq dstSeq = tdm::detect_rotation_sequence<float>(src, srcSeq, dst);
                const tdm::basis_map map = tdm::basis_map::from<float>(src, srcSeq, mixed_signs, dst, dstSeq, mixed_signs);
                if (!map.valid()) {
                    continue;
                }
                for (std::size_t first = 0ul; first + N < points.size(); first += 32ul) {
                    const tdm::vec3<Lanes> p = gather<Lanes>(points, first);
                    const tdm::rad3<Lanes> e = gather<Lanes>(all, first);
                    const tdm::quat<Lanes> q = gather<Lanes>(rotations, first);
                    const tdm::vec3<Lanes> position = tdm::remap_position(p, map);
                    const tdm::vec3<Lanes> direction = tdm::remap_direction(p, map);
                    const tdm::vec3<Lanes> scale = tdm::remap_scale(p, map);
                    const tdm::rad3<Lanes> euler = tdm::remap_rotation(e, map);
                    const tdm::quat<Lanes> rotation = tdm::remap_rotation(q, map);
                    for (std::size_t i = 0ul; i < N; ++i) {
                        const tdm::fvec3& v = points[first + i];
                        const tdm::frad3& t = all[(first + i) % all.size()];
                        const tdm::fquat& r = rotations[(first + i) % rotations.size()];
                        ASSERT_TRUE(same_vec(element(position, i), tdm::remap_position(v, map))) << first + i;
                        ASSERT_TRUE(same_vec(element(direction, i), tdm::remap_direction(v, map))) << first + i;
                        ASSERT_TRUE(same_vec(element(scale, i), tdm::remap_scale(v, map))) << first + i;
                        ASSERT_TRUE(same_angles(element(euler, i), tdm::remap_rotation(t, map))) << first + i;
                        ASSERT_TRUE(same_quat(element(rotation, i), tdm::remap_rotation(r, map))) << first + i;
                    }
                }
            }
        }
    }
}

TYPED_TEST(VectorElementTest, PolynomialsAreTheScalarsPerElement) {
    using Lanes = TypeParam;
    constexpr std::size_t N = width<Lanes>();
    std::vector<float> arguments;
    for (int i = -1200; i <= 1200; ++i) {
        arguments.push_back(static_cast<float>(i) / 1000.0f);
    }
    arguments.push_back(-0.0f);
    for (std::size_t first = 0ul; first < arguments.size(); first += N) {
        Lanes x;
        Lanes y;
        for (std::size_t i = 0ul; i < N; ++i) {
            x.v[i] = arguments[(first + i) % arguments.size()];
            y.v[i] = arguments[(first + i + 7ul) % arguments.size()];
        }
        const Lanes asin = tdm::fastasin(x);
        const Lanes atan2 = tdm::fastatan2(y, x);
        for (std::size_t i = 0ul; i < N; ++i) {
            ASSERT_TRUE(same_bits(asin.v[i], tdm::fastasin(x.v[i]))) << first + i;
            ASSERT_TRUE(same_bits(atan2.v[i], tdm::fastatan2(y.v[i], x.v[i]))) << first + i;
        }
    }
}

TYPED_TEST(VectorElementTest, UnitConversionsAreTheScalarsPerElement) {
    using Lanes = TypeParam;
    constexpr std::size_t N = width<Lanes>();
    Lanes values;
    for (std::size_t i = 0ul; i < N; ++i) {
        values.v[i] = -180.0f + 33.3f * static_cast<float>(i);
    }
    const tdm::rad<Lanes> radians{tdm::deg<Lanes>{values}};
    const tdm::deg<Lanes> degrees{tdm::rad<Lanes>{values}};
    for (std::size_t i = 0ul; i < N; ++i) {
        ASSERT_TRUE(same_bits(radians.value.v[i], tdm::frad{tdm::fdeg{values.v[i]}}.value));
        ASSERT_TRUE(same_bits(degrees.value.v[i], tdm::fdeg{tdm::frad{values.v[i]}}.value));
    }
}

TYPED_TEST(VectorElementTest, ClampIsTheScalarsPerElementToTheBit) {
    using Lanes = TypeParam;
    constexpr std::size_t N = width<Lanes>();
    const float nan = std::numeric_limits<float>::quiet_NaN();
    const float infinity = std::numeric_limits<float>::infinity();
    const std::vector<float> operands{nan, -nan, -infinity, -1.0f, -0.0f, 0.0f, 0.5f, 1.0f, 2.0f, infinity};
    const std::size_t count = operands.size();
    for (std::size_t first = 0ul; first < count * count * count; first += N) {
        Lanes value;
        Lanes low;
        Lanes high;
        for (std::size_t i = 0ul; i < N; ++i) {
            const std::size_t triple = (first + i) % (count * count * count);
            value.v[i] = operands[triple % count];
            low.v[i] = operands[(triple / count) % count];
            high.v[i] = operands[triple / (count * count)];
        }
        const Lanes clamped = tdm::clamp(value, low, high);
        for (std::size_t i = 0ul; i < N; ++i) {
            const float scalar = tdm::clamp(value.v[i], low.v[i], high.v[i]);
            ASSERT_EQ(std::memcmp(&clamped.v[i], &scalar, sizeof(float)), 0) << first + i;
        }
    }
}

TYPED_TEST(VectorElementTest, TwistAndSwingAlgebraIsTheScalarsPerElement) {
    using Lanes = TypeParam;
    constexpr std::size_t N = width<Lanes>();
    const std::vector<tdm::fquat> all = quaternions();
    const float fractions[] = {0.0f, 0.25f, 0.5f, 1.0f, -0.5f, 1.5f};
    for (tdm::dim_t axis = 0u; axis < 3u; ++axis) {
        for (std::size_t first = 0ul; first < all.size(); first += N) {
            const tdm::quat<Lanes> q = gather<Lanes>(all, first);
            const Lanes angle = tdm::twist_angle(q, axis).value;
            const tdm::quat<Lanes> twisted = tdm::twist(q, axis);
            const tdm::quat<Lanes> about = tdm::rotation_about(axis, tdm::rad<Lanes>{angle});
            for (std::size_t i = 0ul; i < N; ++i) {
                const tdm::fquat& s = all[(first + i) % all.size()];
                const float scalarAngle = tdm::twist_angle(s, axis).value;
                ASSERT_TRUE(same_bits(angle.v[i], scalarAngle)) << "axis " << axis << " quaternion " << (first + i);
                ASSERT_TRUE(same_quat(element(twisted, i), tdm::twist(s, axis)))
                    << "axis " << axis << " quaternion " << (first + i);
                ASSERT_TRUE(same_quat(element(about, i), tdm::rotation_about(axis, tdm::frad{scalarAngle})))
                    << "axis " << axis << " quaternion " << (first + i);
            }
            for (const float fraction : fractions) {
                const tdm::quat<Lanes> raised = tdm::pow(q, Lanes{fraction});
                for (std::size_t i = 0ul; i < N; ++i) {
                    const tdm::fquat& s = all[(first + i) % all.size()];
                    ASSERT_TRUE(same_quat(element(raised, i), tdm::pow(s, fraction)))
                        << "fraction " << fraction << " quaternion " << (first + i);
                }
            }
        }
    }
}

// The scalar algebra's contract, pinned where its generic form was written.
TEST(TwistSwingTest, TwistAngleIsTheSignedAngleAboutTheAxisFromEitherHemisphere) {
    for (tdm::dim_t axis = 0u; axis < 3u; ++axis) {
        for (const float angle : {0.0f, 0.3f, -0.3f, 2.5f, -2.5f}) {
            const tdm::fquat q = tdm::rotation_about(axis, tdm::frad{angle});
            ASSERT_NEAR(tdm::twist_angle(q, axis).value, angle, 1e-6f) << axis << " " << angle;
            ASSERT_NEAR(tdm::twist_angle(tdm::negate(q), axis).value, angle, 1e-6f) << axis << " " << angle;
        }
        // The exact half turn, a zero scalar part, is positive from both hemispheres.
        float components[4] = {0.0f, 0.0f, 0.0f, 0.0f};
        components[axis] = 1.0f;
        const tdm::fquat half{components[0], components[1], components[2], components[3]};
        ASSERT_EQ(tdm::twist_angle(half, axis).value, static_cast<float>(exact_pi));
        ASSERT_EQ(tdm::twist_angle(tdm::negate(half), axis).value, static_cast<float>(exact_pi));
    }
    ASSERT_EQ(tdm::twist_angle(tdm::fquat{0.0f, 1.0f, 0.0f, 0.0f}, 0u).value, 0.0f);
}

TEST(TwistSwingTest, TwistIsTheUnitRotationAboutTheAxisAndTheIdentityWhereItVanishes) {
    const tdm::fquat q = tdm::normalize(tdm::fquat{0.3f, 0.5f, -0.2f, 0.7f});
    for (tdm::dim_t axis = 0u; axis < 3u; ++axis) {
        const tdm::fquat t = tdm::twist(q, axis);
        ASSERT_NEAR(t.length(), 1.0f, 1e-6f);
        ASSERT_NEAR(tdm::twist_angle(t, axis).value, tdm::twist_angle(q, axis).value, 1e-6f);
        const tdm::fquat swing = q * tdm::conjugate(t);
        ASSERT_NEAR(tdm::impl::component(swing, axis), 0.0f, 1e-6f);
    }
    ASSERT_TRUE(same_quat(tdm::twist(tdm::fquat{0.0f, 1.0f, 0.0f, 0.0f}, 0u), tdm::fquat{}));
}

TEST(TwistSwingTest, PowScalesTheAngleAlongTheShorterArc) {
    const tdm::fquat q = tdm::rotation_about(2u, tdm::frad{1.2f});
    const tdm::fquat whole = tdm::pow(q, 1.0f);
    ASSERT_NEAR(whole.z, q.z, 1e-6f);
    ASSERT_NEAR(whole.w, q.w, 1e-6f);
    ASSERT_TRUE(same_quat(tdm::pow(q, 0.0f), tdm::fquat{}));
    ASSERT_NEAR(tdm::twist_angle(tdm::pow(q, 0.5f), 2u).value, 0.6f, 1e-6f);
    ASSERT_NEAR(tdm::twist_angle(tdm::pow(tdm::negate(q), 0.5f), 2u).value, 0.6f, 1e-6f);
    const tdm::fquat tiny{1e-8f, 0.0f, 0.0f, 1.0f};
    const tdm::fquat raised = tdm::pow(tiny, 0.5f);
    ASSERT_NEAR(raised.x, 0.5e-8f, 1e-12f);
    ASSERT_NEAR(raised.w, 1.0f, 1e-7f);
    ASSERT_TRUE(same_quat(tdm::pow(tdm::fquat{}, 0.3f), tdm::fquat{}));
    ASSERT_TRUE(same_quat(tdm::pow(tdm::fquat{0.0f, 0.0f, 0.0f, -1.0f}, 0.3f), tdm::fquat{-0.0f, -0.0f, -0.0f, 1.0f}));
    const float near_half_turn = static_cast<float>(exact_pi) - 1e-3f;
    const tdm::fquat wide = tdm::rotation_about(0u, tdm::frad{near_half_turn});
    ASSERT_NEAR(tdm::twist_angle(tdm::pow(wide, 0.5f), 0u).value, near_half_turn * 0.5f, 1e-6f);
    ASSERT_NEAR(tdm::twist_angle(tdm::pow(tdm::negate(wide), 0.5f), 0u).value, near_half_turn * 0.5f, 1e-6f);
}

// The one-lane form branches on the near-identity test where the four-lane form selects and the scalar form
// branches: the same bits element for element on both sides of the threshold.
TEST(TwistSwingTest, PowOverOneLaneIsTheSelectedAndTheScalarFormsBits) {
    using One = lane::lanes<1>;
    using Four = lane::lanes<4>;
    std::vector<tdm::fquat> all = quaternions();
    const float eps = std::numeric_limits<float>::epsilon();
    const tdm::fquat threshold[] = {
        tdm::fquat{1e-8f,  0.0f,  0.0f,   1.0f                },
        tdm::fquat{0.0f,   1e-8f, 0.0f,   -1.0f               },
        tdm::fquat{3e-4f,  0.0f,  0.0f,   1.0f - eps          },
        tdm::fquat{0.0f,   0.0f,  3e-4f,  1.0f - 2.0f * eps   },
        tdm::fquat{-3e-4f, 0.0f,  0.0f,   -(1.0f - eps)       },
        tdm::fquat{0.0f,   0.0f,  -3e-4f, -(1.0f - 2.0f * eps)},
        tdm::fquat{1e-3f,  0.0f,  0.0f,   1.0f - 4.0f * eps   },
        tdm::fquat{0.0f,   0.0f,  0.0f,   1.0f + eps          }
    };
    all.insert(all.end(), std::begin(threshold), std::end(threshold));
    const float fractions[] = {0.0f, 0.25f, 0.5f, 1.0f, -0.5f, 1.5f};
    for (std::size_t first = 0ul; first < all.size(); first += 4ul) {
        const tdm::quat<Four> q = gather<Four>(all, first);
        for (const float fraction : fractions) {
            lane::comparison_count() = 0ul;
            const tdm::quat<Four> selected = tdm::pow(q, Four{fraction});
            ASSERT_EQ(lane::comparison_count(), 2ul) << "the four-lane form compares lanes";
            for (std::size_t i = 0ul; i < 4ul; ++i) {
                const tdm::fquat scalar = all[(first + i) % all.size()];
                lane::comparison_count() = 0ul;
                const tdm::quat<One> branched = tdm::pow(gather<One>(all, first + i), One{fraction});
                ASSERT_EQ(lane::comparison_count(), 0ul) << "the one-lane form compares elements, not lanes";
                ASSERT_TRUE(same_quat(element(branched, 0ul), element(selected, i)))
                    << "fraction " << fraction << " quaternion " << (first + i);
                ASSERT_TRUE(same_quat(element(branched, 0ul), tdm::pow(scalar, fraction)))
                    << "fraction " << fraction << " quaternion " << (first + i);
            }
        }
    }
}

// The scalar slerp's contract, kept by the selected form: the shorter arc, the end points, the near-identity ramp.
TEST(SlerpTest, WalksTheShorterArcBetweenTheEndPoints) {
    const tdm::fquat a = tdm::rotation_about(1u, tdm::frad{0.4f});
    const tdm::fquat b = tdm::rotation_about(1u, tdm::frad{2.0f});
    ASSERT_TRUE(same_quat(tdm::slerp(a, b, 0.0f), a));
    ASSERT_NEAR(tdm::slerp(a, b, 1.0f).y, b.y, 1e-6f);
    ASSERT_NEAR(tdm::twist_angle(tdm::slerp(a, b, 0.5f), 1u).value, 1.2f, 1e-6f);
    ASSERT_NEAR(tdm::twist_angle(tdm::slerp(a, tdm::negate(b), 0.5f), 1u).value, 1.2f, 1e-6f);
    ASSERT_NEAR(tdm::slerp(a, a, 0.5f).y, a.y, 1e-6f);
}

}  // namespace
