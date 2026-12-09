// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "tdmtests/Defs.h"
#include "tdmtests/Helpers.h"

#include "tdm/TDM.h"

#include <cmath>
#include <cstddef>
#include <cstring>
#include <limits>
#include <random>
#include <vector>

TEST(QuatTestConstruction, FromEulerAnglesXYZ1) {
    using namespace tdm::ang_literals;
    const tdm::frad3 euler{tdm::frad{30.0_fdeg}, tdm::frad{-45.0_fdeg}, tdm::frad{-15.0_fdeg}};
    const tdm::fquat q{
        euler,
        tdm::rot_seq::xyz,
        tdm::rot_sign{tdm::rot_dir::positive, tdm::rot_dir::positive, tdm::rot_dir::positive}
    };
    // Intrinsic XYZ: Rx * Ry * Rz (swapped from old zyx)
    ASSERT_NEAR(q.x, 0.1888237f, 1e-4f);
    ASSERT_NEAR(q.y, -0.3976926f, 1e-4f);
    ASSERT_NEAR(q.z, -0.018283f, 1e-4f);
    ASSERT_NEAR(q.w, 0.8976926f, 1e-4f);
}

TEST(QuatTestConstruction, FromEulerAnglesXZY1) {
    using namespace tdm::ang_literals;
    const tdm::frad3 euler{tdm::frad{30.0_fdeg}, tdm::frad{-45.0_fdeg}, tdm::frad{-15.0_fdeg}};
    const tdm::fquat q{
        euler,
        tdm::rot_seq::xzy,
        tdm::rot_sign{tdm::rot_dir::positive, tdm::rot_dir::positive, tdm::rot_dir::positive}
    };
    // Intrinsic XZY: Rx * Rz * Ry (swapped from old yzx)
    ASSERT_NEAR(q.x, 0.2853201f, 1e-4f);
    ASSERT_NEAR(q.y, -0.3976926f, 1e-4f);
    ASSERT_NEAR(q.z, -0.018283f, 1e-4f);
    ASSERT_NEAR(q.w, 0.8718364f, 1e-4f);
}

TEST(QuatTestConstruction, FromEulerAnglesYXZ1) {
    using namespace tdm::ang_literals;
    const tdm::frad3 euler{tdm::frad{30.0_fdeg}, tdm::frad{-45.0_fdeg}, tdm::frad{-15.0_fdeg}};
    const tdm::fquat q{
        euler,
        tdm::rot_seq::yxz,
        tdm::rot_sign{tdm::rot_dir::positive, tdm::rot_dir::positive, tdm::rot_dir::positive}
    };
    // Intrinsic YXZ: Ry * Rx * Rz (swapped from old zxy)
    ASSERT_NEAR(q.x, 0.1888237f, 1e-4f);
    ASSERT_NEAR(q.y, -0.3976926f, 1e-4f);
    ASSERT_NEAR(q.z, -0.2146799f, 1e-4f);
    ASSERT_NEAR(q.w, 0.8718364f, 1e-4f);
}

TEST(QuatTestConstruction, FromEulerAnglesYZX1) {
    using namespace tdm::ang_literals;
    const tdm::frad3 euler{tdm::frad{30.0_fdeg}, tdm::frad{-45.0_fdeg}, tdm::frad{-15.0_fdeg}};
    const tdm::fquat q{
        euler,
        tdm::rot_seq::yzx,
        tdm::rot_sign{tdm::rot_dir::positive, tdm::rot_dir::positive, tdm::rot_dir::positive}
    };
    // Intrinsic YZX: Ry * Rz * Rx (swapped from old xzy)
    ASSERT_NEAR(q.x, 0.1888237f, 1e-4f);
    ASSERT_NEAR(q.y, -0.3352703f, 1e-4f);
    ASSERT_NEAR(q.z, -0.2146799f, 1e-4f);
    ASSERT_NEAR(q.w, 0.8976926f, 1e-4f);
}

TEST(QuatTestConstruction, FromEulerAnglesZXY1) {
    using namespace tdm::ang_literals;
    const tdm::frad3 euler{tdm::frad{30.0_fdeg}, tdm::frad{-45.0_fdeg}, tdm::frad{-15.0_fdeg}};
    const tdm::fquat q{
        euler,
        tdm::rot_seq::zxy,
        tdm::rot_sign{tdm::rot_dir::positive, tdm::rot_dir::positive, tdm::rot_dir::positive}
    };
    // Intrinsic ZXY: Rz * Rx * Ry (swapped from old yxz)
    ASSERT_NEAR(q.x, 0.2853201f, 1e-4f);
    ASSERT_NEAR(q.y, -0.3352703f, 1e-4f);
    ASSERT_NEAR(q.z, -0.018283f, 1e-4f);
    ASSERT_NEAR(q.w, 0.8976926f, 1e-4f);
}

TEST(QuatTestConstruction, FromEulerAnglesZYX1) {
    using namespace tdm::ang_literals;
    const tdm::frad3 euler{tdm::frad{30.0_fdeg}, tdm::frad{-45.0_fdeg}, tdm::frad{-15.0_fdeg}};
    const tdm::fquat q{
        euler,
        tdm::rot_seq::zyx,
        tdm::rot_sign{tdm::rot_dir::positive, tdm::rot_dir::positive, tdm::rot_dir::positive}
    };
    // Intrinsic ZYX: Rz * Ry * Rx (swapped from old xyz)
    ASSERT_NEAR(q.x, 0.2853201f, 1e-4f);
    ASSERT_NEAR(q.y, -0.3352703f, 1e-4f);
    ASSERT_NEAR(q.z, -0.2146799f, 1e-4f);
    ASSERT_NEAR(q.w, 0.8718364f, 1e-4f);
}

TEST(QuatTestConstruction, FromEulerAnglesXYZ2) {
    using namespace tdm::ang_literals;
    const tdm::frad3 euler{tdm::frad{0.0_fdeg}, tdm::frad{-30.0_fdeg}, tdm::frad{-30.0_fdeg}};
    const tdm::fquat q{
        euler,
        tdm::rot_seq::xyz,
        tdm::rot_sign{tdm::rot_dir::positive, tdm::rot_dir::positive, tdm::rot_dir::positive}
    };
    // Intrinsic XYZ (swapped from old zyx)
    ASSERT_NEAR(q.x, -0.06698729f, 1e-4f);
    ASSERT_NEAR(q.y, -0.25f, 1e-4f);
    ASSERT_NEAR(q.z, -0.25f, 1e-4f);
    ASSERT_NEAR(q.w, 0.9330127f, 1e-4f);
}

TEST(QuatTestConstruction, FromEulerAnglesXZY2) {
    using namespace tdm::ang_literals;
    const tdm::frad3 euler{tdm::frad{0.0_fdeg}, tdm::frad{-30.0_fdeg}, tdm::frad{-30.0_fdeg}};
    const tdm::fquat q{
        euler,
        tdm::rot_seq::xzy,
        tdm::rot_sign{tdm::rot_dir::positive, tdm::rot_dir::positive, tdm::rot_dir::positive}
    };
    // Intrinsic XZY (swapped from old yzx)
    ASSERT_NEAR(q.x, 0.0669873f, 1e-4f);
    ASSERT_NEAR(q.y, -0.25f, 1e-4f);
    ASSERT_NEAR(q.z, -0.25f, 1e-4f);
    ASSERT_NEAR(q.w, 0.9330127f, 1e-4f);
}

TEST(QuatTestConstruction, FromEulerAnglesYXZ2) {
    using namespace tdm::ang_literals;
    const tdm::frad3 euler{tdm::frad{0.0_fdeg}, tdm::frad{-30.0_fdeg}, tdm::frad{-30.0_fdeg}};
    const tdm::fquat q{
        euler,
        tdm::rot_seq::yxz,
        tdm::rot_sign{tdm::rot_dir::positive, tdm::rot_dir::positive, tdm::rot_dir::positive}
    };
    // Intrinsic YXZ (swapped from old zxy)
    ASSERT_NEAR(q.x, -0.0669873f, 1e-4f);
    ASSERT_NEAR(q.y, -0.25f, 1e-4f);
    ASSERT_NEAR(q.z, -0.25f, 1e-4f);
    ASSERT_NEAR(q.w, 0.9330127f, 1e-4f);
}

TEST(QuatTestConstruction, FromEulerAnglesYZX2) {
    using namespace tdm::ang_literals;
    const tdm::frad3 euler{tdm::frad{0.0_fdeg}, tdm::frad{-30.0_fdeg}, tdm::frad{-30.0_fdeg}};
    const tdm::fquat q{
        euler,
        tdm::rot_seq::yzx,
        tdm::rot_sign{tdm::rot_dir::positive, tdm::rot_dir::positive, tdm::rot_dir::positive}
    };
    // Intrinsic YZX (swapped from old xzy)
    ASSERT_NEAR(q.x, -0.0669873f, 1e-4f);
    ASSERT_NEAR(q.y, -0.25f, 1e-4f);
    ASSERT_NEAR(q.z, -0.25f, 1e-4f);
    ASSERT_NEAR(q.w, 0.9330127f, 1e-4f);
}

TEST(QuatTestConstruction, FromEulerAnglesZXY2) {
    using namespace tdm::ang_literals;
    const tdm::frad3 euler{tdm::frad{0.0_fdeg}, tdm::frad{-30.0_fdeg}, tdm::frad{-30.0_fdeg}};
    const tdm::fquat q{
        euler,
        tdm::rot_seq::zxy,
        tdm::rot_sign{tdm::rot_dir::positive, tdm::rot_dir::positive, tdm::rot_dir::positive}
    };
    // Intrinsic ZXY (swapped from old yxz)
    ASSERT_NEAR(q.x, 0.0669873f, 1e-4f);
    ASSERT_NEAR(q.y, -0.25f, 1e-4f);
    ASSERT_NEAR(q.z, -0.25f, 1e-4f);
    ASSERT_NEAR(q.w, 0.9330127f, 1e-4f);
}

TEST(QuatTestConstruction, FromEulerAnglesZYX2) {
    using namespace tdm::ang_literals;
    const tdm::frad3 euler{tdm::frad{0.0_fdeg}, tdm::frad{-30.0_fdeg}, tdm::frad{-30.0_fdeg}};
    const tdm::fquat q{
        euler,
        tdm::rot_seq::zyx,
        tdm::rot_sign{tdm::rot_dir::positive, tdm::rot_dir::positive, tdm::rot_dir::positive}
    };
    // Intrinsic ZYX (swapped from old xyz)
    ASSERT_NEAR(q.x, 0.0669873f, 1e-4f);
    ASSERT_NEAR(q.y, -0.25f, 1e-4f);
    ASSERT_NEAR(q.z, -0.25f, 1e-4f);
    ASSERT_NEAR(q.w, 0.9330127f, 1e-4f);
}

TEST(QuatTestConstruction, ToEulerAnglesXYZ1) {
    using namespace tdm::ang_literals;
    // Intrinsic XYZ (swapped from old zyx input)
    const tdm::fquat q{0.1888237f, -0.3976926f, -0.018283f, 0.8976926f};
    const tdm::frad3 result =
        q.euler(tdm::rot_seq::xyz, tdm::rot_sign{tdm::rot_dir::positive, tdm::rot_dir::positive, tdm::rot_dir::positive});
    ASSERT_NEAR(result[0].value, tdm::frad{30.0_fdeg}.value, 1e-4f);
    ASSERT_NEAR(result[1].value, tdm::frad{-45.0_fdeg}.value, 1e-4f);
    ASSERT_NEAR(result[2].value, tdm::frad{-15.0_fdeg}.value, 1e-4f);
}

TEST(QuatTestConstruction, ToEulerAnglesXZY1) {
    using namespace tdm::ang_literals;
    // Intrinsic XZY (swapped from old yzx input)
    const tdm::fquat q{0.2853201f, -0.3976926f, -0.018283f, 0.8718364f};
    const tdm::frad3 result =
        q.euler(tdm::rot_seq::xzy, tdm::rot_sign{tdm::rot_dir::positive, tdm::rot_dir::positive, tdm::rot_dir::positive});
    ASSERT_NEAR(result[0].value, tdm::frad{30.0_fdeg}.value, 1e-4f);
    ASSERT_NEAR(result[1].value, tdm::frad{-45.0_fdeg}.value, 1e-4f);
    ASSERT_NEAR(result[2].value, tdm::frad{-15.0_fdeg}.value, 1e-4f);
}

TEST(QuatTestConstruction, ToEulerAnglesYXZ1) {
    using namespace tdm::ang_literals;
    // Intrinsic YXZ (swapped from old zxy input)
    const tdm::fquat q{0.1888237f, -0.3976926f, -0.2146799f, 0.8718364f};
    const tdm::frad3 result =
        q.euler(tdm::rot_seq::yxz, tdm::rot_sign{tdm::rot_dir::positive, tdm::rot_dir::positive, tdm::rot_dir::positive});
    ASSERT_NEAR(result[0].value, tdm::frad{30.0_fdeg}.value, 1e-4f);
    ASSERT_NEAR(result[1].value, tdm::frad{-45.0_fdeg}.value, 1e-4f);
    ASSERT_NEAR(result[2].value, tdm::frad{-15.0_fdeg}.value, 1e-4f);
}

TEST(QuatTestConstruction, ToEulerAnglesYZX1) {
    using namespace tdm::ang_literals;
    // Intrinsic YZX (swapped from old xzy input)
    const tdm::fquat q{0.1888237f, -0.3352703f, -0.2146799f, 0.8976926f};
    const tdm::frad3 result =
        q.euler(tdm::rot_seq::yzx, tdm::rot_sign{tdm::rot_dir::positive, tdm::rot_dir::positive, tdm::rot_dir::positive});
    ASSERT_NEAR(result[0].value, tdm::frad{30.0_fdeg}.value, 1e-4f);
    ASSERT_NEAR(result[1].value, tdm::frad{-45.0_fdeg}.value, 1e-4f);
    ASSERT_NEAR(result[2].value, tdm::frad{-15.0_fdeg}.value, 1e-4f);
}

TEST(QuatTestConstruction, ToEulerAnglesZXY1) {
    using namespace tdm::ang_literals;
    // Intrinsic ZXY (swapped from old yxz input)
    const tdm::fquat q{0.2853201f, -0.3352703f, -0.018283f, 0.8976926f};
    const tdm::frad3 result =
        q.euler(tdm::rot_seq::zxy, tdm::rot_sign{tdm::rot_dir::positive, tdm::rot_dir::positive, tdm::rot_dir::positive});
    ASSERT_NEAR(result[0].value, tdm::frad{30.0_fdeg}.value, 1e-4f);
    ASSERT_NEAR(result[1].value, tdm::frad{-45.0_fdeg}.value, 1e-4f);
    ASSERT_NEAR(result[2].value, tdm::frad{-15.0_fdeg}.value, 1e-4f);
}

TEST(QuatTestConstruction, ToEulerAnglesZYX1) {
    using namespace tdm::ang_literals;
    // Intrinsic ZYX (swapped from old xyz input)
    const tdm::fquat q{0.2853201f, -0.3352703f, -0.2146799f, 0.8718364f};
    const tdm::frad3 result =
        q.euler(tdm::rot_seq::zyx, tdm::rot_sign{tdm::rot_dir::positive, tdm::rot_dir::positive, tdm::rot_dir::positive});
    ASSERT_NEAR(result[0].value, tdm::frad{30.0_fdeg}.value, 1e-4f);
    ASSERT_NEAR(result[1].value, tdm::frad{-45.0_fdeg}.value, 1e-4f);
    ASSERT_NEAR(result[2].value, tdm::frad{-15.0_fdeg}.value, 1e-4f);
}

TEST(QuatTestConstruction, ToEulerAnglesXYZ2) {
    using namespace tdm::ang_literals;
    // Intrinsic XYZ (swapped from old zyx input)
    const tdm::fquat q{-0.06698729f, -0.25f, -0.25f, 0.9330127f};
    const tdm::frad3 result =
        q.euler(tdm::rot_seq::xyz, tdm::rot_sign{tdm::rot_dir::positive, tdm::rot_dir::positive, tdm::rot_dir::positive});
    ASSERT_NEAR(result[0].value, tdm::frad{0.0_fdeg}.value, 1e-4f);
    ASSERT_NEAR(result[1].value, tdm::frad{-30.0_fdeg}.value, 1e-4f);
    ASSERT_NEAR(result[2].value, tdm::frad{-30.0_fdeg}.value, 1e-4f);
}

TEST(QuatTestConstruction, ToEulerAnglesXZY2) {
    using namespace tdm::ang_literals;
    // Intrinsic XZY (swapped from old yzx input)
    const tdm::fquat q{0.0669873f, -0.25f, -0.25f, 0.9330127f};
    const tdm::frad3 result =
        q.euler(tdm::rot_seq::xzy, tdm::rot_sign{tdm::rot_dir::positive, tdm::rot_dir::positive, tdm::rot_dir::positive});
    ASSERT_NEAR(result[0].value, tdm::frad{0.0_fdeg}.value, 1e-4f);
    ASSERT_NEAR(result[1].value, tdm::frad{-30.0_fdeg}.value, 1e-4f);
    ASSERT_NEAR(result[2].value, tdm::frad{-30.0_fdeg}.value, 1e-4f);
}

TEST(QuatTestConstruction, ToEulerAnglesYXZ2) {
    using namespace tdm::ang_literals;
    // Intrinsic YXZ (swapped from old zxy input)
    const tdm::fquat q{-0.0669873f, -0.25f, -0.25f, 0.9330127f};
    const tdm::frad3 result =
        q.euler(tdm::rot_seq::yxz, tdm::rot_sign{tdm::rot_dir::positive, tdm::rot_dir::positive, tdm::rot_dir::positive});
    ASSERT_NEAR(result[0].value, tdm::frad{0.0_fdeg}.value, 1e-4f);
    ASSERT_NEAR(result[1].value, tdm::frad{-30.0_fdeg}.value, 1e-4f);
    ASSERT_NEAR(result[2].value, tdm::frad{-30.0_fdeg}.value, 1e-4f);
}

TEST(QuatTestConstruction, ToEulerAnglesYZX2) {
    using namespace tdm::ang_literals;
    // Intrinsic YZX (swapped from old xzy input)
    const tdm::fquat q{-0.0669873f, -0.25f, -0.25f, 0.9330127f};
    const tdm::frad3 result =
        q.euler(tdm::rot_seq::yzx, tdm::rot_sign{tdm::rot_dir::positive, tdm::rot_dir::positive, tdm::rot_dir::positive});
    ASSERT_NEAR(result[0].value, tdm::frad{0.0_fdeg}.value, 1e-4f);
    ASSERT_NEAR(result[1].value, tdm::frad{-30.0_fdeg}.value, 1e-4f);
    ASSERT_NEAR(result[2].value, tdm::frad{-30.0_fdeg}.value, 1e-4f);
}

TEST(QuatTestConstruction, ToEulerAnglesZXY2) {
    using namespace tdm::ang_literals;
    // Intrinsic ZXY (swapped from old yxz input)
    const tdm::fquat q{0.0669873f, -0.25f, -0.25f, 0.9330127f};
    const tdm::frad3 result =
        q.euler(tdm::rot_seq::zxy, tdm::rot_sign{tdm::rot_dir::positive, tdm::rot_dir::positive, tdm::rot_dir::positive});
    ASSERT_NEAR(result[0].value, tdm::frad{0.0_fdeg}.value, 1e-4f);
    ASSERT_NEAR(result[1].value, tdm::frad{-30.0_fdeg}.value, 1e-4f);
    ASSERT_NEAR(result[2].value, tdm::frad{-30.0_fdeg}.value, 1e-4f);
}

TEST(QuatTestConstruction, ToEulerAnglesZYX2) {
    using namespace tdm::ang_literals;
    // Intrinsic ZYX (swapped from old xyz input)
    const tdm::fquat q{0.0669873f, -0.25f, -0.25f, 0.9330127f};
    const tdm::frad3 result =
        q.euler(tdm::rot_seq::zyx, tdm::rot_sign{tdm::rot_dir::positive, tdm::rot_dir::positive, tdm::rot_dir::positive});
    ASSERT_NEAR(result[0].value, tdm::frad{0.0_fdeg}.value, 1e-4f);
    ASSERT_NEAR(result[1].value, tdm::frad{-30.0_fdeg}.value, 1e-4f);
    ASSERT_NEAR(result[2].value, tdm::frad{-30.0_fdeg}.value, 1e-4f);
}

TEST(QuatTestConstruction, Concatenation) {
    const tdm::fquat q1{0.1888237f, -0.3976926f, -0.018283f, 0.8976926f};
    const tdm::fquat q2{-0.06698729f, -0.24999999f, -0.24999999f, 0.93301270f};
    const tdm::fquat qc = q1 * q2;
    ASSERT_NEAR(qc.x, 0.210893303f, 1e-4f);
    ASSERT_NEAR(qc.y, -0.547044694f, 1e-4f);
    ASSERT_NEAR(qc.z, -0.315327674f, 1e-4f);
    ASSERT_NEAR(qc.w, 0.746213555f, 1e-4f);
}

// Test that all-negative rot_sign quaternion is conjugate to all-positive rot_sign quaternion
// negative_sign(theta) = positive_sign(-theta)
TEST(QuatTestConstruction, AllNegativeSignEqualsConjugateAllPositiveSign) {
    const tdm::frad3 angles{tdm::frad{tdm::fdeg{30.0f}}, tdm::frad{tdm::fdeg{-45.0f}}, tdm::frad{tdm::fdeg{60.0f}}};

    // Build quaternion with positive rotation direction convention
    const tdm::fquat quat_pos(angles,
                              tdm::rot_seq::xyz,
                              tdm::rot_sign{tdm::rot_dir::positive, tdm::rot_dir::positive, tdm::rot_dir::positive});

    // Build quaternion with positive convention using negated angles
    const tdm::frad3 negated_angles = -angles;
    const tdm::fquat quat_pos_negated(negated_angles,
                                      tdm::rot_seq::xyz,
                                      tdm::rot_sign{tdm::rot_dir::positive, tdm::rot_dir::positive, tdm::rot_dir::positive});

    // Build quaternion with negative rotation direction convention
    const tdm::fquat quat_neg(angles,
                              tdm::rot_seq::xyz,
                              tdm::rot_sign{tdm::rot_dir::negative, tdm::rot_dir::negative, tdm::rot_dir::negative});

    // negative_sign(theta) should equal positive_sign(-theta)
    ASSERT_NEAR(quat_neg.x, quat_pos_negated.x, 0.0001f);
    ASSERT_NEAR(quat_neg.y, quat_pos_negated.y, 0.0001f);
    ASSERT_NEAR(quat_neg.z, quat_pos_negated.z, 0.0001f);
    ASSERT_NEAR(quat_neg.w, quat_pos_negated.w, 0.0001f);
}

// Test that new dst_signs {+,-,+} with negative rot_sign quat = old dst_signs {-,+,-} with positive rot_sign quat
TEST(QuatTestConstruction, RotationSignAbleToProduceSameQuaternionWithDifferentInputSigns) {
    const tdm::frad3 extracted_angles{tdm::frad{tdm::fdeg{45.0f}}, tdm::frad{tdm::fdeg{30.0f}}, tdm::frad{tdm::fdeg{-60.0f}}};

    // Old scheme: apply {-,+,-} then build positive rotation direction quat
    const tdm::frad3 old_adjusted{-extracted_angles[0], extracted_angles[1], -extracted_angles[2]};
    const tdm::fquat quat_old(old_adjusted,
                              tdm::rot_seq::xyz,
                              tdm::rot_sign{tdm::rot_dir::positive, tdm::rot_dir::positive, tdm::rot_dir::positive});

    // New scheme: apply {+,-,+} then build negative rotation direction quat
    const tdm::frad3 new_adjusted{extracted_angles[0], -extracted_angles[1], extracted_angles[2]};
    const tdm::fquat quat_new(new_adjusted,
                              tdm::rot_seq::xyz,
                              tdm::rot_sign{tdm::rot_dir::negative, tdm::rot_dir::negative, tdm::rot_dir::negative});

    // Both should produce the same quaternion
    ASSERT_NEAR(quat_old.x, quat_new.x, 0.0001f);
    ASSERT_NEAR(quat_old.y, quat_new.y, 0.0001f);
    ASSERT_NEAR(quat_old.z, quat_new.z, 0.0001f);
    ASSERT_NEAR(quat_old.w, quat_new.w, 0.0001f);
}

namespace {

namespace lock {

constexpr tdm::rot_seq sequences[] =
    {tdm::rot_seq::xyz, tdm::rot_seq::xzy, tdm::rot_seq::yxz, tdm::rot_seq::yzx, tdm::rot_seq::zxy, tdm::rot_seq::zyx};

constexpr tdm::rot_sign positive{tdm::rot_dir::positive, tdm::rot_dir::positive, tdm::rot_dir::positive};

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

// The angle the middle sine belongs to and the angle the lock arm zeroes, per sequence.
tdm::dim_t middle_of(tdm::rot_seq seq) {
    switch (seq) {
    case tdm::rot_seq::xyz:
        return 1u;
    case tdm::rot_seq::xzy:
        return 2u;
    case tdm::rot_seq::yxz:
        return 0u;
    case tdm::rot_seq::yzx:
        return 2u;
    case tdm::rot_seq::zxy:
        return 0u;
    case tdm::rot_seq::zyx:
        return 1u;
    }
    return 1u;
}

tdm::dim_t zeroed_of(tdm::rot_seq seq) {
    switch (seq) {
    case tdm::rot_seq::xyz:
        return 2u;
    case tdm::rot_seq::xzy:
        return 1u;
    case tdm::rot_seq::yxz:
        return 2u;
    case tdm::rot_seq::yzx:
        return 0u;
    case tdm::rot_seq::zxy:
        return 1u;
    case tdm::rot_seq::zyx:
        return 2u;
    }
    return 2u;
}

// The middle sine as the extraction forms it.
template<typename T>
T sine_term(const tdm::quat<T>& q, tdm::rot_seq seq) {
    const T xy2 = q.x * (q.y + q.y);
    const T xz2 = q.x * (q.z + q.z);
    const T yz2 = q.y * (q.z + q.z);
    const T wx2 = q.w * (q.x + q.x);
    const T wy2 = q.w * (q.y + q.y);
    const T wz2 = q.w * (q.z + q.z);
    switch (seq) {
    case tdm::rot_seq::xyz:
        return xz2 - wy2;
    case tdm::rot_seq::xzy:
        return xy2 + wz2;
    case tdm::rot_seq::yxz:
        return yz2 + wx2;
    case tdm::rot_seq::yzx:
        return xy2 - wz2;
    case tdm::rot_seq::zxy:
        return yz2 - wx2;
    case tdm::rot_seq::zyx:
        return xz2 + wy2;
    }
    return T{};
}

// The regular arm of the extraction, operation for operation over the dispatched arcsine and atan2: what every
// quaternion away from the lock extracts to.
template<typename T>
tdm::rad3<T> regular_arm(const tdm::quat<T>& q, tdm::rot_seq seq, tdm::rot_sign signs) {
    const T one{static_cast<T>(1.0)};
    const T x2 = q.x + q.x;
    const T y2 = q.y + q.y;
    const T z2 = q.z + q.z;
    const T xx2 = q.x * x2;
    const T xy2 = q.x * y2;
    const T xz2 = q.x * z2;
    const T yy2 = q.y * y2;
    const T yz2 = q.y * z2;
    const T zz2 = q.z * z2;
    const T wx2 = q.w * x2;
    const T wy2 = q.w * y2;
    const T wz2 = q.w * z2;
    T x{};
    T y{};
    T z{};
    switch (seq) {
    case tdm::rot_seq::xyz:
        y = tdm::impl::asin(-(xz2 - wy2));
        x = tdm::impl::atan2(yz2 + wx2, one - (xx2 + yy2));
        z = tdm::impl::atan2(xy2 + wz2, one - (yy2 + zz2));
        break;
    case tdm::rot_seq::xzy:
        z = tdm::impl::asin(xy2 + wz2);
        x = tdm::impl::atan2(wx2 - yz2, one - (xx2 + zz2));
        y = tdm::impl::atan2(wy2 - xz2, one - (yy2 + zz2));
        break;
    case tdm::rot_seq::yxz:
        x = tdm::impl::asin(yz2 + wx2);
        y = tdm::impl::atan2(wy2 - xz2, one - (xx2 + yy2));
        z = tdm::impl::atan2(wz2 - xy2, one - (xx2 + zz2));
        break;
    case tdm::rot_seq::yzx:
        z = tdm::impl::asin(-(xy2 - wz2));
        x = tdm::impl::atan2(yz2 + wx2, one - (xx2 + zz2));
        y = tdm::impl::atan2(xz2 + wy2, one - (yy2 + zz2));
        break;
    case tdm::rot_seq::zxy:
        x = tdm::impl::asin(-(yz2 - wx2));
        y = tdm::impl::atan2(xz2 + wy2, one - (xx2 + yy2));
        z = tdm::impl::atan2(xy2 + wz2, one - (xx2 + zz2));
        break;
    case tdm::rot_seq::zyx:
        y = tdm::impl::asin(xz2 + wy2);
        x = tdm::impl::atan2(wx2 - yz2, one - (xx2 + yy2));
        z = tdm::impl::atan2(wz2 - xy2, one - (yy2 + zz2));
        break;
    }
    return tdm::rad3<T>{tdm::rad<T>{x * static_cast<T>(signs.x)},
                        tdm::rad<T>{y * static_cast<T>(signs.y)},
                        tdm::rad<T>{z * static_cast<T>(signs.z)}};
}

template<typename T>
bool same_bits_of(T a, T b) {
    return std::memcmp(&a, &b, sizeof(T)) == 0;
}

template<typename T>
bool finite(const tdm::rad3<T>& e) {
    return std::isfinite(e[0].value) && std::isfinite(e[1].value) && std::isfinite(e[2].value);
}

// Equal angle for angle to the turn.
template<typename T>
::testing::AssertionResult same_rotation_angles(const tdm::rad3<T>& a, const tdm::rad3<T>& b, T tolerance) {
    const T turn = static_cast<T>(2.0) * static_cast<T>(tdm::pi());
    for (tdm::dim_t i = 0u; i < 3u; ++i) {
        const T difference = std::fabs(std::remainder(a[i].value - b[i].value, turn));
        if (!(difference <= tolerance)) {
            return ::testing::AssertionFailure() << "angle " << i << ": " << a[i].value << " vs " << b[i].value;
        }
    }
    return ::testing::AssertionSuccess();
}

template<typename T>
::testing::AssertionResult
recomposes(const tdm::rad3<T>& e, tdm::rot_seq seq, tdm::rot_sign signs, const tdm::mat3<T>& m, T tolerance) {
    const tdm::mat3<T> back = tdm::euler2mat(e, seq, signs);
    for (tdm::dim_t r = 0u; r < 3u; ++r) {
        for (tdm::dim_t c = 0u; c < 3u; ++c) {
            if (!(std::fabs(back(r, c) - m(r, c)) <= tolerance)) {
                return ::testing::AssertionFailure() << "(" << r << ", " << c << "): " << back(r, c) << " vs " << m(r, c);
            }
        }
    }
    return ::testing::AssertionSuccess();
}

template<typename T>
tdm::quat<T> half_turn_about(T x, T y, T z) {
    const T n = std::sqrt(x * x + y * y + z * z);
    return tdm::quat<T>{x / n, y / n, z / n, T{}};
}

// A half turn as the half angle builds it: the unit axis by the sine of a quarter turn, the cosine the scalar part,
// normalized.
template<typename T>
tdm::quat<T> half_turn_by_half_angle_about(T x, T y, T z) {
    const T n = std::sqrt(x * x + y * y + z * z);
    const T half = static_cast<T>(0.5) * static_cast<T>(tdm::pi());
    const T s = std::sin(half);
    return tdm::normalize(tdm::quat<T>{x / n * s, y / n * s, z / n * s, std::cos(half)});
}

// The half turns about the diagonals between two axes, in both constructions, each locking two sequences at one pole,
// and the quarter turns about each axis from both hemispheres, each locking the two sequences whose middle it is.
template<typename T>
std::vector<tdm::quat<T>> lock_poses() {
    std::vector<tdm::quat<T>> all;
    const T axes[6][3] = {
        {1, 0,  1 },
        {1, 0,  -1},
        {0, 1,  1 },
        {0, 1,  -1},
        {1, 1,  0 },
        {1, -1, 0 }
    };
    for (const auto& axis : axes) {
        all.push_back(half_turn_about(axis[0], axis[1], axis[2]));
        all.push_back(half_turn_by_half_angle_about(axis[0], axis[1], axis[2]));
    }
    const T quarter = static_cast<T>(0.5) * static_cast<T>(tdm::pi());
    for (tdm::dim_t axis = 0u; axis < 3u; ++axis) {
        for (const T sign : {static_cast<T>(1), static_cast<T>(-1)}) {
            const tdm::quat<T> q = tdm::rotation_about(axis, tdm::rad<T>{sign * quarter});
            all.push_back(q);
            all.push_back(-q);
        }
    }
    return all;
}

// A unit quaternion whose middle sine under `seq` is `target` to the bit: the two components the sine multiplies
// split a unit sum of squares so that their product lands within two ulps of the target, and the scalar part times
// twice the remaining component, a power of two, supplies the residual exactly, a few epsilon over a unit squared
// length.
template<typename T>
tdm::quat<T> with_sine(tdm::rot_seq seq, T target) {
    std::size_t first = 0ul;
    std::size_t second = 2ul;
    std::size_t remaining = 1ul;
    bool subtracted = true;
    switch (seq) {
    case tdm::rot_seq::xyz:
        break;
    case tdm::rot_seq::zyx:
        subtracted = false;
        break;
    case tdm::rot_seq::xzy:
        second = 1ul;
        remaining = 2ul;
        subtracted = false;
        break;
    case tdm::rot_seq::yzx:
        second = 1ul;
        remaining = 2ul;
        break;
    case tdm::rot_seq::yxz:
        first = 1ul;
        remaining = 0ul;
        subtracted = false;
        break;
    case tdm::rot_seq::zxy:
        first = 1ul;
        remaining = 0ul;
        break;
    }
    const T one{static_cast<T>(1)};
    const T two{static_cast<T>(2)};
    const T magnitude = std::fabs(target);
    const T sum = std::sqrt(one + magnitude);
    const T spread = std::sqrt(std::fmax(one - magnitude, T{}));
    const T a = (sum + spread) / two;
    const T b = std::copysign((sum - spread) / two, target);
    const T residual = a * (b + b) - target;
    const int k = std::numeric_limits<T>::digits / 2;
    const T v = std::ldexp(one, -k);
    const T w = subtracted ? std::ldexp(residual, k - 1) : -std::ldexp(residual, k - 1);
    T c[3] = {T{}, T{}, T{}};
    c[first] = a;
    c[second] = b;
    c[remaining] = v;
    return tdm::quat<T>{c[0], c[1], c[2], w};
}

}  // namespace lock

template<typename T>
struct QuatEulerLockTest : ::testing::Test {};

using LockElements = ::testing::Types<float, double>;

TYPED_TEST_SUITE(QuatEulerLockTest, LockElements, );

// Every lock pose extracts from the quaternion what it extracts from its matrix, to the turn, and both readings
// recompose the matrix; a sequence a pose does not lock extracts regularly, from both forms alike.
TYPED_TEST(QuatEulerLockTest, HalfTurnsAndQuarterTurnsExtractAsTheirMatrixDoesAndRecompose) {
    using T = TypeParam;
    const T tolerance = static_cast<T>(64) * std::numeric_limits<T>::epsilon();
    const std::vector<tdm::rot_sign> signs = lock::sign_triples();
    std::size_t pose = 0ul;
    for (const tdm::quat<T>& q : lock::lock_poses<T>()) {
        const tdm::mat3<T> m = tdm::quat2mat(q);
        for (const tdm::rot_seq seq : lock::sequences) {
            for (const tdm::rot_sign& sign : signs) {
                const tdm::rad3<T> fromQuat = q.euler(seq, sign);
                const tdm::rad3<T> fromMat = tdm::mat2euler(m, seq, sign);
                ASSERT_TRUE(lock::finite(fromQuat)) << "pose " << pose << " sequence " << static_cast<int>(seq);
                ASSERT_TRUE(lock::finite(fromMat)) << "pose " << pose << " sequence " << static_cast<int>(seq);
                ASSERT_TRUE(lock::same_rotation_angles(fromQuat, fromMat, tolerance))
                    << "pose " << pose << " sequence " << static_cast<int>(seq);
                ASSERT_TRUE(lock::recomposes(fromQuat, seq, sign, m, tolerance))
                    << "quaternion, pose " << pose << " sequence " << static_cast<int>(seq);
                ASSERT_TRUE(lock::recomposes(fromMat, seq, sign, m, tolerance))
                    << "matrix, pose " << pose << " sequence " << static_cast<int>(seq);
            }
        }
        ++pose;
    }
}

// The half turn about (1, 0, 1), built by the half angle, reads in XYZ as the half-turn roll at the negative pole,
// (pi, -pi/2, 0), in float as in double.
TYPED_TEST(QuatEulerLockTest, TheHalfTurnAboutTheXZDiagonalIsTheHalfTurnRollAtTheNegativePole) {
    using T = TypeParam;
    const T pi = static_cast<T>(tdm::pi());
    const T tolerance = static_cast<T>(4) * std::numeric_limits<T>::epsilon();
    const tdm::quat<T> q = lock::half_turn_by_half_angle_about<T>(1, 0, 1);
    const tdm::rad3<T> e = q.euler(tdm::rot_seq::xyz, lock::positive);
    ASSERT_NEAR(std::fabs(e[0].value), pi, tolerance);
    ASSERT_EQ(e[1].value, -(static_cast<T>(0.5) * pi));
    ASSERT_EQ(e[2].value, T{});
    const tdm::rad3<double> wide = lock::half_turn_by_half_angle_about<double>(1, 0, 1).euler(tdm::rot_seq::xyz, lock::positive);
    const tdm::rad3<T> narrowed{tdm::rad<T>{static_cast<T>(wide[0].value)},
                                tdm::rad<T>{static_cast<T>(wide[1].value)},
                                tdm::rad<T>{static_cast<T>(wide[2].value)}};
    ASSERT_TRUE(lock::same_rotation_angles(e, narrowed, tolerance));
}

// The lock arm begins eight epsilon under a unit sine: a sine at the threshold or past it, a unit one and one over
// included, reads the pole exactly with the coupled angle zeroed, one ulp under keeps the regular arm, neither reads
// NaN, and both recompose within twice the lock arm's bound, the cosine of the middle angle at the threshold.
TYPED_TEST(QuatEulerLockTest, TheLockArmBeginsEightEpsilonUnderAUnitSine) {
    using T = TypeParam;
    const T eps = std::numeric_limits<T>::epsilon();
    const T one{static_cast<T>(1)};
    const T threshold = one - static_cast<T>(8) * eps;
    const T under = std::nextafter(threshold, T{});
    const T half_pi = static_cast<T>(0.5) * static_cast<T>(tdm::pi());
    const T tolerance = static_cast<T>(8) * std::sqrt(eps);
    for (const tdm::rot_seq seq : lock::sequences) {
        for (const T sign : {one, -one}) {
            for (const T magnitude : {threshold, one, one + eps, under}) {
                const T target = sign * magnitude;
                const tdm::quat<T> q = lock::with_sine(seq, target);
                ASSERT_EQ(lock::sine_term(q, seq), target);
                ASSERT_NEAR(q.length2(), one, static_cast<T>(4) * eps);
                const bool locked = magnitude >= threshold;
                const tdm::mat3<T> m = tdm::quat2mat(q);
                const tdm::rad3<T> e = q.euler(seq, lock::positive);
                ASSERT_TRUE(lock::finite(e)) << "sine " << target << " sequence " << static_cast<int>(seq);
                ASSERT_EQ(std::fabs(e[lock::middle_of(seq)].value) == half_pi, locked)
                    << "sine " << target << " sequence " << static_cast<int>(seq);
                if (locked) {
                    ASSERT_EQ(e[lock::zeroed_of(seq)].value, T{}) << "sine " << target << " sequence " << static_cast<int>(seq);
                }
                ASSERT_TRUE(lock::recomposes(e, seq, lock::positive, m, tolerance))
                    << "sine " << target << " sequence " << static_cast<int>(seq);
                const tdm::rad3<T> fromMat = tdm::mat2euler(m, seq, lock::positive);
                ASSERT_TRUE(lock::finite(fromMat)) << "sine " << target << " sequence " << static_cast<int>(seq);
                ASSERT_TRUE(lock::recomposes(fromMat, seq, lock::positive, m, tolerance))
                    << "matrix, sine " << target << " sequence " << static_cast<int>(seq);
            }
        }
    }
}

// Away from the lock the extraction is the regular arm's bits in every sequence and sign.
TYPED_TEST(QuatEulerLockTest, AwayFromTheLockTheExtractionIsTheRegularArmsBits) {
    using T = TypeParam;
    const T threshold = static_cast<T>(1) - static_cast<T>(8) * std::numeric_limits<T>::epsilon();
    const T pi = static_cast<T>(tdm::pi());
    std::vector<tdm::quat<T>> all;
    for (int i = 0; i < 13; ++i) {
        for (int j = 0; j < 13; ++j) {
            for (int k = 0; k < 13; ++k) {
                const tdm::rad3<T> triple{tdm::rad<T>{-pi + static_cast<T>(i) * (pi / static_cast<T>(6))},
                                          tdm::rad<T>{-pi + static_cast<T>(j) * (pi / static_cast<T>(6))},
                                          tdm::rad<T>{-pi + static_cast<T>(k) * (pi / static_cast<T>(6))}};
                for (const tdm::rot_seq seq : lock::sequences) {
                    all.push_back(tdm::quat<T>{triple, seq, lock::positive});
                }
            }
        }
    }
    std::mt19937 generator{54u};
    const T unit = static_cast<T>(2.0) / static_cast<T>(16777216.0);
    for (int n = 0; n < 2000; ++n) {
        const tdm::quat<T> q{static_cast<T>(generator() >> 8u) * unit - static_cast<T>(1),
                             static_cast<T>(generator() >> 8u) * unit - static_cast<T>(1),
                             static_cast<T>(generator() >> 8u) * unit - static_cast<T>(1),
                             static_cast<T>(generator() >> 8u) * unit - static_cast<T>(1)};
        if (q.length2() > static_cast<T>(1e-2)) {
            all.push_back(tdm::normalize(q));
        }
    }
    const std::vector<tdm::rot_sign> signs = lock::sign_triples();
    std::size_t compared = 0ul;
    for (const tdm::quat<T>& q : all) {
        for (const tdm::rot_seq seq : lock::sequences) {
            if (std::fabs(lock::sine_term(q, seq)) >= threshold) {
                continue;
            }
            for (const tdm::rot_sign& sign : signs) {
                const tdm::rad3<T> e = q.euler(seq, sign);
                const tdm::rad3<T> regular = lock::regular_arm(q, seq, sign);
                for (tdm::dim_t i = 0u; i < 3u; ++i) {
                    ASSERT_TRUE(lock::same_bits_of(e[i].value, regular[i].value))
                        << "sequence " << static_cast<int>(seq) << " angle " << i << ": " << e[i].value << " vs "
                        << regular[i].value;
                }
                ++compared;
            }
        }
    }
    ASSERT_GT(compared, 500000ul);
}

TEST(QuatTestArithmetic, ScalarFormsScaleEachComponent) {
    const tdm::fquat q{1.0f, 2.0f, 4.0f, 8.0f};
    ASSERT_EQ(q * 2.0f, (tdm::fquat{2.0f, 4.0f, 8.0f, 16.0f}));
    ASSERT_EQ(2.0f * q, (tdm::fquat{2.0f, 4.0f, 8.0f, 16.0f}));
    ASSERT_EQ(q / 2.0f, (tdm::fquat{0.5f, 1.0f, 2.0f, 4.0f}));
}

}  // namespace
