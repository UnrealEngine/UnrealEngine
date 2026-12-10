// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#define TDM_INLINE_POLICY TDM_INLINE_POLICY_AGGRESSIVE

#include "tdmtests/Defs.h"
#include "tdmtests/LaneElement.h"

#include "tdm/TDM.h"

#include <cmath>
#include <cstddef>
#include <vector>

static_assert(TDM_INLINE_POLICY == TDM_INLINE_POLICY_AGGRESSIVE, "the policy this translation unit set must be the one read");
static_assert(TDM_INLINE_POLICY_NORMAL != TDM_INLINE_POLICY_AGGRESSIVE, "the two policies must be distinct");

// The polynomial bodies under the aggressive policy: the same values as under the normal policy (TestComputations.cpp).
TEST(InlinePolicyTest, FastAsinAndAtan2UnderAggressivePolicy) {
    for (int i = -10; i <= 10; ++i) {
        const float x = static_cast<float>(i) / 10.0f;
        ASSERT_NEAR(tdm::fastasin(x), std::asin(x), 1e-6f);
        ASSERT_NEAR(tdm::fastatan2(x, 0.5f), std::atan2(x, 0.5f), 1e-6f);
        ASSERT_NEAR(tdm::fastatan2(0.5f, x), std::atan2(0.5f, x), 1e-6f);
    }
}

// The twist and swing algebra under the aggressive policy: the same values as under the normal policy
// (TestComputations.cpp and TestVectorElement.cpp).
TEST(InlinePolicyTest, TwistSwingAlgebraUnderAggressivePolicy) {
    const tdm::fquat q = tdm::normalize(tdm::fquat{0.3f, -0.2f, 0.5f, 0.7f});
    const tdm::fquat conj = tdm::conjugate(q);
    ASSERT_EQ(conj.x, -q.x);
    ASSERT_EQ(conj.y, -q.y);
    ASSERT_EQ(conj.z, -q.z);
    ASSERT_EQ(conj.w, q.w);
    const tdm::fquat identity = q * tdm::inverse(q);
    ASSERT_NEAR(identity.x, 0.0f, 1e-6f);
    ASSERT_NEAR(identity.y, 0.0f, 1e-6f);
    ASSERT_NEAR(identity.z, 0.0f, 1e-6f);
    ASSERT_NEAR(identity.w, 1.0f, 1e-6f);
    for (tdm::dim_t axis = 0u; axis < 3u; ++axis) {
        const float component = (axis == 0u) ? q.x : ((axis == 1u) ? q.y : q.z);
        ASSERT_NEAR(tdm::twist_angle(q, axis).value, 2.0f * std::atan2(component, q.w), 1e-6f) << axis;
        const tdm::fquat twisted = tdm::twist(q, axis);
        const float scale = 1.0f / std::sqrt(component * component + q.w * q.w);
        ASSERT_NEAR((axis == 0u) ? twisted.x : ((axis == 1u) ? twisted.y : twisted.z), component * scale, 1e-6f) << axis;
        ASSERT_NEAR(twisted.w, q.w * scale, 1e-6f) << axis;
    }
    const tdm::fquat half = tdm::pow(q, 0.5f);
    const tdm::fquat whole = half * half;
    ASSERT_NEAR(whole.x, q.x, 1e-6f);
    ASSERT_NEAR(whole.y, q.y, 1e-6f);
    ASSERT_NEAR(whole.z, q.z, 1e-6f);
    ASSERT_NEAR(whole.w, q.w, 1e-6f);
}

// The lane forms under the aggressive policy, the shape a kernel reads them in: the one-lane form of pow (branching
// on the element values) and the four-lane form (selecting), twist_angle, twist, inverse and conjugate over both
// widths, against the scalar forms bit for bit over TestVectorElement.cpp's quaternions.
TEST(InlinePolicyTest, LaneFormsOfTheTwistSwingAlgebraUnderAggressivePolicy) {
    using One = lane::lanes<1>;
    using Four = lane::lanes<4>;
    const std::vector<tdm::fquat> all = quaternions();
    const float fractions[] = {0.0f, 0.25f, 0.5f, 1.0f, -0.5f, 1.5f};
    for (std::size_t first = 0ul; first < all.size(); first += 4ul) {
        const tdm::quat<Four> four = gather<Four>(all, first);
        const tdm::quat<Four> inverted = tdm::inverse(four);
        const tdm::quat<Four> conjugated = tdm::conjugate(four);
        for (std::size_t i = 0ul; i < 4ul; ++i) {
            const tdm::fquat& s = all[(first + i) % all.size()];
            const tdm::quat<One> one = gather<One>(all, first + i);
            ASSERT_TRUE(same_quat(element(inverted, i), tdm::inverse(s))) << "quaternion " << (first + i);
            ASSERT_TRUE(same_quat(element(tdm::inverse(one), 0ul), tdm::inverse(s))) << "quaternion " << (first + i);
            ASSERT_TRUE(same_quat(element(conjugated, i), tdm::conjugate(s))) << "quaternion " << (first + i);
            ASSERT_TRUE(same_quat(element(tdm::conjugate(one), 0ul), tdm::conjugate(s))) << "quaternion " << (first + i);
        }
        for (tdm::dim_t axis = 0u; axis < 3u; ++axis) {
            const Four angle = tdm::twist_angle(four, axis).value;
            const tdm::quat<Four> twisted = tdm::twist(four, axis);
            for (std::size_t i = 0ul; i < 4ul; ++i) {
                const tdm::fquat& s = all[(first + i) % all.size()];
                const tdm::quat<One> one = gather<One>(all, first + i);
                const float scalar_angle = tdm::twist_angle(s, axis).value;
                ASSERT_TRUE(same_bits(angle.v[i], scalar_angle)) << "axis " << axis << " quaternion " << (first + i);
                ASSERT_TRUE(same_bits(tdm::twist_angle(one, axis).value.v[0], scalar_angle))
                    << "axis " << axis << " quaternion " << (first + i);
                ASSERT_TRUE(same_quat(element(twisted, i), tdm::twist(s, axis)))
                    << "axis " << axis << " quaternion " << (first + i);
                ASSERT_TRUE(same_quat(element(tdm::twist(one, axis), 0ul), tdm::twist(s, axis)))
                    << "axis " << axis << " quaternion " << (first + i);
            }
        }
        for (const float fraction : fractions) {
            lane::comparison_count() = 0ul;
            const tdm::quat<Four> selected = tdm::pow(four, Four{fraction});
            ASSERT_EQ(lane::comparison_count(), 2ul) << "the four-lane form compares lanes";
            for (std::size_t i = 0ul; i < 4ul; ++i) {
                const tdm::fquat& s = all[(first + i) % all.size()];
                lane::comparison_count() = 0ul;
                const tdm::quat<One> branched = tdm::pow(gather<One>(all, first + i), One{fraction});
                ASSERT_EQ(lane::comparison_count(), 0ul) << "the one-lane form compares elements, not lanes";
                ASSERT_TRUE(same_quat(element(selected, i), tdm::pow(s, fraction)))
                    << "fraction " << fraction << " quaternion " << (first + i);
                ASSERT_TRUE(same_quat(element(branched, 0ul), tdm::pow(s, fraction)))
                    << "fraction " << fraction << " quaternion " << (first + i);
            }
        }
    }
}
