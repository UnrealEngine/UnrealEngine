// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "tdmtests/Defs.h"

#include "tdm/TDM.h"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <type_traits>
#include <vector>

// The test lane element and the inputs and bit comparisons the lane-form tests share: TestVectorElement.cpp reads it under
// the default inline policy, TestInlinePolicy.cpp under the aggressive one.
namespace {

// MSVC can auto-vectorize a loop of libm calls into its vector libm (the `__vdecl_*` functions), whose results differ
// from the scalar functions by an ulp; VS2015 does so under /fp:precise. The pin of this file is the scalar function
// per element, so the per-element loops below forbid it.
#if defined(_MSC_VER) && !defined(__clang__)
    #define LANE_SCALAR_LOOP __pragma(loop(no_vector))
#else
    #define LANE_SCALAR_LOOP
#endif

// An N-wide element: the operators tdm's formulas write, with its `tdm::element` specialization below carrying the
// rest. Comparisons yield a mask of all-ones elements, `select` blends by it, N 1 is not wide and `value` its element,
// and the math functions are the platform's per element, so every instantiation here is the `float` one N times over
// and compares to its bits; N runs over the one-lane form and the three lane widths.
namespace lane {

template<std::size_t N>
struct lanes {
    using value_type = float;
    float v[N];

    lanes() :
        v{} {
    }

    explicit lanes(float value) {
        for (std::size_t i = 0ul; i < N; ++i) {
            v[i] = value;
        }
    }

    static lanes mask(const bool (&bits)[N]) {
        lanes m;
        for (std::size_t i = 0ul; i < N; ++i) {
            const std::uint32_t all = bits[i] ? 0xFFFFFFFFu : 0u;
            std::memcpy(&m.v[i], &all, sizeof(float));
        }
        return m;
    }

    lanes& operator+=(const lanes& r) {
        for (std::size_t i = 0ul; i < N; ++i) {
            v[i] += r.v[i];
        }
        return *this;
    }

    lanes& operator-=(const lanes& r) {
        for (std::size_t i = 0ul; i < N; ++i) {
            v[i] -= r.v[i];
        }
        return *this;
    }

    lanes& operator*=(const lanes& r) {
        for (std::size_t i = 0ul; i < N; ++i) {
            v[i] *= r.v[i];
        }
        return *this;
    }

    lanes& operator/=(const lanes& r) {
        for (std::size_t i = 0ul; i < N; ++i) {
            v[i] /= r.v[i];
        }
        return *this;
    }
};

template<std::size_t N>
inline lanes<N> operator+(lanes<N> l, const lanes<N>& r) {
    return l += r;
}

template<std::size_t N>
inline lanes<N> operator-(lanes<N> l, const lanes<N>& r) {
    return l -= r;
}

template<std::size_t N>
inline lanes<N> operator*(lanes<N> l, const lanes<N>& r) {
    return l *= r;
}

template<std::size_t N>
inline lanes<N> operator/(lanes<N> l, const lanes<N>& r) {
    return l /= r;
}

template<std::size_t N>
inline lanes<N> operator-(const lanes<N>& a) {
    lanes<N> out;
    for (std::size_t i = 0ul; i < N; ++i) {
        out.v[i] = -a.v[i];
    }
    return out;
}

// Every comparison of two lanes counts, so a test can tell the branching form (which compares elements) from the
// selecting form (which compares lanes).
inline std::size_t& comparison_count() {
    static std::size_t count = 0ul;
    return count;
}

template<std::size_t N, typename F>
inline lanes<N> compared(const lanes<N>& l, const lanes<N>& r, F f) {
    ++comparison_count();
    bool bits[N];
    // VS2017 for x86 (19.16) otherwise subtracts a register from itself where this loop inlines beside the radicand
    // differences of mat2quat over eight lanes, so four of them come out zero. The mark is that compiler's
    // alone, so every other one compiles this loop as written.
#if defined(_MSC_VER) && !defined(__clang__) && defined(_M_IX86) && (_MSC_VER >= 1910) && (_MSC_VER < 1920)
    LANE_SCALAR_LOOP
#endif
    for (std::size_t i = 0ul; i < N; ++i) {
        bits[i] = f(l.v[i], r.v[i]);
    }
    return lanes<N>::mask(bits);
}

template<std::size_t N>
inline lanes<N> operator<(const lanes<N>& l, const lanes<N>& r) {
    return compared(l, r, [](float a, float b) { return a < b; });
}

template<std::size_t N>
inline lanes<N> operator>(const lanes<N>& l, const lanes<N>& r) {
    return compared(l, r, [](float a, float b) { return a > b; });
}

template<std::size_t N>
inline lanes<N> operator<=(const lanes<N>& l, const lanes<N>& r) {
    return compared(l, r, [](float a, float b) { return a <= b; });
}

template<std::size_t N>
inline lanes<N> operator>=(const lanes<N>& l, const lanes<N>& r) {
    return compared(l, r, [](float a, float b) { return a >= b; });
}

template<std::size_t N>
inline lanes<N> operator==(const lanes<N>& l, const lanes<N>& r) {
    return compared(l, r, [](float a, float b) { return a == b; });
}

template<std::size_t N, typename F>
inline lanes<N> mapped(const lanes<N>& a, F f) {
    lanes<N> out;
    LANE_SCALAR_LOOP
    for (std::size_t i = 0ul; i < N; ++i) {
        out.v[i] = f(a.v[i]);
    }
    return out;
}

// The functions a lane type keeps in its own namespace, as decoys: a tdm site that reaches one by argument-dependent
// lookup fails to compile here.
template<std::size_t N>
struct reached_by_lookup : std::false_type {};

template<std::size_t N>
inline lanes<N> select(const lanes<N>&, const lanes<N>&, const lanes<N>&) {
    static_assert(reached_by_lookup<N>::value, "select found by argument-dependent lookup");
    return lanes<N>{};
}

template<std::size_t N>
inline lanes<N> abs(const lanes<N>&) {
    static_assert(reached_by_lookup<N>::value, "abs found by argument-dependent lookup");
    return lanes<N>{};
}

template<std::size_t N>
inline lanes<N> sqrt(const lanes<N>&) {
    static_assert(reached_by_lookup<N>::value, "sqrt found by argument-dependent lookup");
    return lanes<N>{};
}

template<std::size_t N>
inline lanes<N> copysign(const lanes<N>&, const lanes<N>&) {
    static_assert(reached_by_lookup<N>::value, "copysign found by argument-dependent lookup");
    return lanes<N>{};
}

template<std::size_t N>
inline lanes<N> sin(const lanes<N>&) {
    static_assert(reached_by_lookup<N>::value, "sin found by argument-dependent lookup");
    return lanes<N>{};
}

template<std::size_t N>
inline lanes<N> cos(const lanes<N>&) {
    static_assert(reached_by_lookup<N>::value, "cos found by argument-dependent lookup");
    return lanes<N>{};
}

template<std::size_t N>
inline lanes<N> asin(const lanes<N>&) {
    static_assert(reached_by_lookup<N>::value, "asin found by argument-dependent lookup");
    return lanes<N>{};
}

template<std::size_t N>
inline lanes<N> acos(const lanes<N>&) {
    static_assert(reached_by_lookup<N>::value, "acos found by argument-dependent lookup");
    return lanes<N>{};
}

template<std::size_t N>
inline lanes<N> atan2(const lanes<N>&, const lanes<N>&) {
    static_assert(reached_by_lookup<N>::value, "atan2 found by argument-dependent lookup");
    return lanes<N>{};
}

}  // namespace lane

}  // namespace

namespace tdm {

template<std::size_t N>
struct element<lane::lanes<N>> {
    using type = float;
    using mask = lane::lanes<N>;
    static constexpr bool wide = (N > 1ul);

    static type value(const lane::lanes<N>& v) {
        static_assert(N == 1ul, "value reads an element that is not wide");
        return v.v[0];
    }

    static lane::lanes<N> select(const mask& m, const lane::lanes<N>& a, const lane::lanes<N>& b) {
        lane::lanes<N> out;
        for (std::size_t i = 0ul; i < N; ++i) {
            std::uint32_t bits;
            std::uint32_t x;
            std::uint32_t y;
            std::memcpy(&bits, &m.v[i], sizeof(bits));
            std::memcpy(&x, &a.v[i], sizeof(x));
            std::memcpy(&y, &b.v[i], sizeof(y));
            const std::uint32_t z = (bits & x) | (~bits & y);
            std::memcpy(&out.v[i], &z, sizeof(z));
        }
        return out;
    }

    static lane::lanes<N> abs(const lane::lanes<N>& a) {
        return lane::mapped(a, [](float x) { return std::fabs(x); });
    }

    static lane::lanes<N> sqrt(const lane::lanes<N>& a) {
        return lane::mapped(a, [](float x) { return std::sqrt(x); });
    }

    static lane::lanes<N> copysign(const lane::lanes<N>& magnitude, const lane::lanes<N>& sign) {
        lane::lanes<N> out;
        for (std::size_t i = 0ul; i < N; ++i) {
            out.v[i] = std::copysign(magnitude.v[i], sign.v[i]);
        }
        return out;
    }

    static lane::lanes<N> sin(const lane::lanes<N>& a) {
        return lane::mapped(a, [](float x) { return std::sin(x); });
    }

    static lane::lanes<N> cos(const lane::lanes<N>& a) {
        return lane::mapped(a, [](float x) { return std::cos(x); });
    }

    static lane::lanes<N> asin(const lane::lanes<N>& a) {
        return lane::mapped(a, [](float x) { return std::asin(x); });
    }

    static lane::lanes<N> acos(const lane::lanes<N>& a) {
        return lane::mapped(a, [](float x) { return std::acos(x); });
    }

    static lane::lanes<N> atan2(const lane::lanes<N>& y, const lane::lanes<N>& x) {
        lane::lanes<N> out;
        LANE_SCALAR_LOOP
        for (std::size_t i = 0ul; i < N; ++i) {
            out.v[i] = std::atan2(y.v[i], x.v[i]);
        }
        return out;
    }
};

static_assert(!element<float>::wide, "a scalar is not wide");
static_assert(!element<lane::lanes<1>>::wide, "the one-lane form is not wide");
static_assert(element<lane::lanes<4>>::wide, "a wider vector is wide");
static_assert(is_scalar_element<float>::value && !is_scalar_element<lane::lanes<1>>::value,
              "a scalar is its own element, the one-lane form is not");
static_assert(std::is_same<element<float>::mask, bool>::value, "a scalar's mask is bool");

}  // namespace tdm

namespace {

constexpr double exact_pi = 3.14159265358979323846;

struct split_mix32 {
    std::uint32_t state;

    std::uint32_t next() {
        state += 0x9E3779B9u;
        std::uint32_t z = state;
        z = (z ^ (z >> 16u)) * 0x85EBCA6Bu;
        z = (z ^ (z >> 13u)) * 0xC2B2AE35u;
        return z ^ (z >> 16u);
    }

    float signed_unit() {
        return static_cast<float>(next() >> 8u) * (2.0f / 16777216.0f) - 1.0f;
    }
};

// Euler triples in radians: a grid over [-pi, pi], the gimbal neighbourhoods of every axis, angles past a full
// turn and random triples.
inline std::vector<tdm::frad3> euler_triples() {
    std::vector<tdm::frad3> triples;
    const float pi = static_cast<float>(exact_pi);
    for (int i = 0; i < 13; ++i) {
        for (int j = 0; j < 13; ++j) {
            for (int k = 0; k < 13; ++k) {
                triples.push_back(tdm::frad3{tdm::frad{-pi + static_cast<float>(i) * (2.0f * pi / 12.0f)},
                                             tdm::frad{-pi + static_cast<float>(j) * (2.0f * pi / 12.0f)},
                                             tdm::frad{-pi + static_cast<float>(k) * (2.0f * pi / 12.0f)}});
            }
        }
    }
    const float deltas[] = {0.0f, 1e-7f, -1e-7f, 1e-6f, -1e-6f, 1e-5f, -1e-5f, 1e-4f, -1e-4f, 1e-3f, -1e-3f, 1e-2f, -1e-2f};
    for (std::size_t middle = 0ul; middle < 3ul; ++middle) {
        for (const float sign : {1.0f, -1.0f}) {
            for (const float delta : deltas) {
                for (int i = 0; i < 5; ++i) {
                    for (int k = 0; k < 5; ++k) {
                        const float others[2] = {-pi + static_cast<float>(i) * (2.0f * pi / 4.0f),
                                                 -pi + static_cast<float>(k) * (2.0f * pi / 4.0f)};
                        float angles[3];
                        std::size_t other = 0ul;
                        for (std::size_t axis = 0ul; axis < 3ul; ++axis) {
                            if (axis == middle) {
                                angles[axis] = sign * (pi * 0.5f) + delta;
                            } else {
                                angles[axis] = others[other];
                                ++other;
                            }
                        }
                        triples.push_back(tdm::frad3{tdm::frad{angles[0]}, tdm::frad{angles[1]}, tdm::frad{angles[2]}});
                    }
                }
            }
        }
    }
    for (const float turns : {1.5f, -1.5f, 3.0f, -3.0f, 10.25f, -10.25f}) {
        triples.push_back(tdm::frad3{tdm::frad{turns * 2.0f * pi}, tdm::frad{0.3f}, tdm::frad{-0.7f}});
        triples.push_back(tdm::frad3{tdm::frad{0.3f}, tdm::frad{turns * 2.0f * pi}, tdm::frad{-0.7f}});
        triples.push_back(tdm::frad3{tdm::frad{0.3f}, tdm::frad{-0.7f}, tdm::frad{turns * 2.0f * pi}});
    }
    split_mix32 rng{7u};
    for (int n = 0; n < 4000; ++n) {
        triples.push_back(tdm::frad3{tdm::frad{rng.signed_unit() * 2.0f * pi},
                                     tdm::frad{rng.signed_unit() * 2.0f * pi},
                                     tdm::frad{rng.signed_unit() * 2.0f * pi}});
    }
    return triples;
}

// Quaternions: the triples' under xyz, random unit and non-unit ones, the identity, the axis half turns, the
// exact-lock quaternions whose middle sine reaches 1 in float and middle sines on both sides of the gimbal-lock
// threshold.
inline std::vector<tdm::fquat> quaternions() {
    std::vector<tdm::fquat> all;
    const tdm::rot_sign positive{tdm::rot_dir::positive, tdm::rot_dir::positive, tdm::rot_dir::positive};
    for (const tdm::frad3& t : euler_triples()) {
        all.push_back(tdm::fquat{t, tdm::rot_seq::xyz, positive});
    }
    split_mix32 rng{11u};
    for (int n = 0; n < 4000; ++n) {
        tdm::fquat q{rng.signed_unit(), rng.signed_unit(), rng.signed_unit(), rng.signed_unit()};
        if (q.length2() != 0.0f) {
            q.normalize();
        }
        all.push_back(q);
    }
    for (int n = 0; n < 4000; ++n) {
        all.push_back(tdm::fquat{rng.signed_unit(), rng.signed_unit(), rng.signed_unit(), rng.signed_unit()});
    }
    all.push_back(tdm::fquat{0.0f, 0.0f, 0.0f, 1.0f});
    all.push_back(tdm::fquat{1.0f, 0.0f, 0.0f, 0.0f});
    all.push_back(tdm::fquat{0.0f, 1.0f, 0.0f, 0.0f});
    all.push_back(tdm::fquat{0.0f, 0.0f, 1.0f, 0.0f});
    all.push_back(tdm::fquat{0.0f, 0.0f, 0.0f, -1.0f});
    all.push_back(tdm::fquat{0.0f, 0.0f, 0.0f, 0.0f});
    for (const float s : {0.70710677f, 0.7071068f, -0.70710677f, -0.7071068f}) {
        for (std::size_t a = 0ul; a < 4ul; ++a) {
            for (std::size_t b = 0ul; b < 4ul; ++b) {
                if (a == b) {
                    continue;
                }
                float c[4] = {0.0f, 0.0f, 0.0f, 0.0f};
                c[a] = s;
                c[b] = std::fabs(s);
                all.push_back(tdm::fquat{c[0], c[1], c[2], c[3]});
            }
        }
    }
    // The scalar part on both sides of pow's near-identity threshold, a hair short of the identity and a hair short
    // of a half turn, in both hemispheres.
    const float epsilon = std::numeric_limits<float>::epsilon();
    for (const float w : {1.0f - epsilon, std::nextafter(1.0f - epsilon, 1.0f), 0.99999f, 1e-3f, 1e-7f, -1e-7f}) {
        const float s = std::sqrt(1.0f - w * w);
        all.push_back(tdm::fquat{s, 0.0f, 0.0f, w});
        all.push_back(tdm::fquat{-s, 0.0f, 0.0f, -w});
        all.push_back(tdm::fquat{0.0f, s * 0.6f, s * 0.8f, w});
        all.push_back(tdm::fquat{0.0f, s * -0.6f, s * -0.8f, -w});
    }
    // The two components a middle sine multiplies, the other two zero, each within eight ulps of 1 / sqrt(2) in both
    // signs: for every sequence, sine terms on both sides of the gimbal-lock threshold.
    const std::size_t multiplied[3][2] = {
        {0ul, 2ul},
        {0ul, 1ul},
        {1ul, 2ul}
    };
    for (const auto& pair : multiplied) {
        for (const float sign : {1.0f, -1.0f}) {
            float a = 0.70710677f;
            for (int i = 0; i < 8; ++i) {
                a = std::nextafter(a, 0.0f);
            }
            for (int i = 0; i < 17; ++i) {
                float b = 0.70710677f;
                for (int j = 0; j < 8; ++j) {
                    b = std::nextafter(b, 0.0f);
                }
                for (int j = 0; j < 17; ++j) {
                    float c[4] = {0.0f, 0.0f, 0.0f, 0.0f};
                    c[pair[0]] = a;
                    c[pair[1]] = sign * b;
                    all.push_back(tdm::fquat{c[0], c[1], c[2], c[3]});
                    b = std::nextafter(b, 1.0f);
                }
                a = std::nextafter(a, 1.0f);
            }
        }
    }
    return all;
}

inline bool same_bits(float a, float b) {
    if (std::isnan(a) || std::isnan(b)) {
        return std::isnan(a) && std::isnan(b);
    }
    return std::memcmp(&a, &b, sizeof(float)) == 0;
}

template<typename TLanes>
constexpr std::size_t width() {
    return sizeof(TLanes::v) / sizeof(float);
}

template<typename TLanes>
tdm::quat<TLanes> gather(const std::vector<tdm::fquat>& all, std::size_t first) {
    tdm::quat<TLanes> q;
    for (std::size_t i = 0ul; i < width<TLanes>(); ++i) {
        const tdm::fquat& s = all[(first + i) % all.size()];
        q.x.v[i] = s.x;
        q.y.v[i] = s.y;
        q.z.v[i] = s.z;
        q.w.v[i] = s.w;
    }
    return q;
}

template<typename TLanes>
tdm::fquat element(const tdm::quat<TLanes>& q, std::size_t i) {
    return tdm::fquat{q.x.v[i], q.y.v[i], q.z.v[i], q.w.v[i]};
}

inline ::testing::AssertionResult same_quat(const tdm::fquat& a, const tdm::fquat& b) {
    if (same_bits(a.x, b.x) && same_bits(a.y, b.y) && same_bits(a.z, b.z) && same_bits(a.w, b.w)) {
        return ::testing::AssertionSuccess();
    }
    return ::testing::AssertionFailure() << "(" << a.x << ", " << a.y << ", " << a.z << ", " << a.w << ") vs (" << b.x << ", "
                                         << b.y << ", " << b.z << ", " << b.w << ")";
}

}  // namespace
