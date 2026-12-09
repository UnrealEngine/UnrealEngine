// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#include "dnactests/Defs.h"

#include "dnacalib/utils/Algorithm.h"

#include <cstdint>
#include <limits>

namespace dnac2 {

TEST(TestAlgorithm, ExtractTranslationMatrix) {
    using namespace tdm::ang_literals;
    tdm::fvec3 t{1.5f, 0.6f, -0.2f};
    auto transform =
        dnac2::getTransformationMatrix(t,
                                       dnac2::rad3{1.0_frad, -2.0_frad, 3.5_frad},
                                       tdm::rot_seq::xyz,
                                       tdm::rot_sign{tdm::rot_dir::positive, tdm::rot_dir::positive, tdm::rot_dir::positive});
    auto tActual = dnac2::extractTranslationMatrix(transform);
    auto tExpected = tdm::translate(t);
    for (auto i = 0u; i < tActual.rows(); i++) {
        for (auto j = 0u; j < tActual.columns(); j++) {
            ASSERT_NEAR(tActual[i][j], tExpected[i][j], 0.0001f);
        }
    }
}

TEST(TestAlgorithm, ExtractRotationMatrix) {
    using namespace tdm::ang_literals;
    dnac2::rad3 r{1.5_frad, 0.6_frad, -0.2_frad};
    auto transform =
        dnac2::getTransformationMatrix({1.0f, -2.0f, 3.5f},
                                       r,
                                       tdm::rot_seq::xyz,
                                       tdm::rot_sign{tdm::rot_dir::positive, tdm::rot_dir::positive, tdm::rot_dir::positive});
    auto rActual = dnac2::extractRotationMatrix(transform);
    auto rExpected = tdm::rotate(r[0],
                                 r[1],
                                 r[2],
                                 tdm::rot_seq::xyz,
                                 tdm::rot_sign{tdm::rot_dir::positive, tdm::rot_dir::positive, tdm::rot_dir::positive});
    for (auto i = 0u; i < rActual.rows(); i++) {
        for (auto j = 0u; j < rActual.columns(); j++) {
            ASSERT_NEAR(rActual[i][j], rExpected[i][j], 0.0001f);
        }
    }
}

TEST(TestAlgorithm, ExtractRotationVector) {
    using namespace tdm::ang_literals;
    dnac2::rad3 r{0.5_frad, 0.6_frad, 0.2_frad};
    const tdm::rot_seq rotSeq = tdm::rot_seq::xyz;
    const tdm::rot_sign rotSigns = {tdm::rot_dir::positive, tdm::rot_dir::positive, tdm::rot_dir::positive};
    auto transform = tdm::rotate(r[0], r[1], r[2], rotSeq, rotSigns);
    auto rActual = dnac2::extractRotationVector(transform, rotSeq, rotSigns);
    for (std::size_t i = 0u; i < 3u; i++) {
        ASSERT_NEAR(r[i].value, rActual[i].value, 0.0001f);
    }
}

TEST(TestAlgorithm, ExtractRotationVectorEdgeCase) {
    using namespace tdm::ang_literals;
    dnac2::rad3 r{dnac2::rad{60.0_fdeg}, dnac2::rad{90.0_fdeg}, dnac2::rad{0.0_fdeg}};
    const tdm::rot_seq rotSeq = tdm::rot_seq::xyz;
    const tdm::rot_sign rotSigns = {tdm::rot_dir::positive, tdm::rot_dir::positive, tdm::rot_dir::positive};
    auto transform = tdm::rotate(r[0], r[1], r[2], rotSeq, rotSigns);
    auto rActual = dnac2::extractRotationVector(transform, rotSeq, rotSigns);
    for (std::size_t i = 0u; i < 3u; i++) {
        ASSERT_NEAR(r[i].value, rActual[i].value, 0.0001f);
    }
}

TEST(TestAlgorithm, ExtractRotationVectorAllSequencesAndSigns) {
    using namespace tdm::ang_literals;
    const tdm::rot_seq sequences[] =
        {tdm::rot_seq::xyz, tdm::rot_seq::xzy, tdm::rot_seq::yxz, tdm::rot_seq::yzx, tdm::rot_seq::zxy, tdm::rot_seq::zyx};
    const tdm::rot_sign signCombos[] = {{tdm::rot_dir::positive, tdm::rot_dir::positive, tdm::rot_dir::positive},
                                        {tdm::rot_dir::negative, tdm::rot_dir::positive, tdm::rot_dir::positive},
                                        {tdm::rot_dir::positive, tdm::rot_dir::negative, tdm::rot_dir::positive},
                                        {tdm::rot_dir::positive, tdm::rot_dir::positive, tdm::rot_dir::negative},
                                        {tdm::rot_dir::negative, tdm::rot_dir::negative, tdm::rot_dir::negative}};
    const dnac2::rad3 r{0.5_frad, -0.6_frad, 0.2_frad};
    for (const auto seq : sequences) {
        for (const auto& signs : signCombos) {
            const auto transform = tdm::rotate(r, seq, signs);
            const auto rExtracted = dnac2::extractRotationVector(transform, seq, signs);
            // Compare recomposed matrices instead of angles to sidestep multi-representation
            // ambiguities of Euler decompositions.
            const auto recomposed = tdm::rotate(rExtracted, seq, signs);
            for (auto i = 0u; i < transform.rows(); i++) {
                for (auto j = 0u; j < transform.columns(); j++) {
                    ASSERT_NEAR(recomposed[i][j], transform[i][j], 0.0001f)
                        << "seq=" << static_cast<int>(seq) << " signs=" << static_cast<int>(signs.x) << ","
                        << static_cast<int>(signs.y) << "," << static_cast<int>(signs.z) << " element (" << i << "," << j << ")";
                }
            }
        }
    }
}

TEST(TestAlgorithm, ApplyDeltaToJointNonDefaultConventions) {
    using namespace tdm::ang_literals;
    const auto seq = tdm::rot_seq::zyx;
    const tdm::rot_sign signs{tdm::rot_dir::positive, tdm::rot_dir::negative, tdm::rot_dir::positive};
    const dnac2::rad3 rotation{0.4_frad, -0.3_frad, 0.7_frad};
    const dnac2::rad3 deltaRotation{0.1_frad, 0.2_frad, -0.15_frad};
    dnac2::Joint joint{nullptr,
                       std::numeric_limits<std::uint16_t>::max(),
                       tdm::fvec3{},
                       dnac2::rad3{},
                       seq,
                       signs,
                       dnac2::Joint::allocator_type{}};
    joint.setRotation(rotation);

    dnac2::applyDeltaToJoint(joint, {}, deltaRotation, {});

    const auto expected = tdm::rotate(deltaRotation, seq, signs) * tdm::rotate(rotation, seq, signs);
    const auto actual = tdm::rotate(joint.getRotation(), seq, signs);
    for (auto i = 0u; i < expected.rows(); i++) {
        for (auto j = 0u; j < expected.columns(); j++) {
            ASSERT_NEAR(actual[i][j], expected[i][j], 0.0001f);
        }
    }
}

TEST(TestAlgorithm, ExtractTranslationVector) {
    using namespace tdm::ang_literals;
    tdm::fvec3 t{0.1f, -0.6f, 1.2f};
    auto transform =
        dnac2::getTransformationMatrix(t,
                                       dnac2::rad3{1.0_frad, -2.0_frad, 3.5_frad},
                                       tdm::rot_seq::xyz,
                                       tdm::rot_sign{tdm::rot_dir::positive, tdm::rot_dir::positive, tdm::rot_dir::positive});
    auto tActual = dnac2::extractTranslationVector(transform);
    for (std::size_t i = 0u; i < 3u; i++) {
        ASSERT_NEAR(t[i], tActual[i], 0.0001f);
    }
}

}  // namespace dnac2
