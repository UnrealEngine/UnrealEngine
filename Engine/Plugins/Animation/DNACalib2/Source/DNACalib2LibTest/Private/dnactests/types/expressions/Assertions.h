// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "dnactests/Defs.h"

#include "dnacalib/types/expressions/RawCalculationData.h"

namespace dnac2 {

inline void assertRawExpressionEQ(const dnac2::RawExpression& actual,
                                  const dnac2::RawExpression& expected,
                                  bool compareSculpts = true) {

    ASSERT_ELEMENTS_AND_SIZE_EQ(actual.meshIndices, expected.meshIndices);
    ASSERT_ELEMENTS_AND_SIZE_EQ(actual.deformationTypes, expected.deformationTypes);
    ASSERT_EQ(actual.phases.size(), expected.phases.size());

    for (std::uint16_t phaseIdx = {}; phaseIdx < static_cast<std::uint16_t>(expected.phases.size()); ++phaseIdx) {
        ASSERT_EQ(actual.phases[phaseIdx].joints.size(), expected.phases[phaseIdx].joints.size());

        const auto jointCount = static_cast<std::uint16_t>(actual.phases[phaseIdx].joints.size());
        for (std::uint16_t jntIdx = 0u; jntIdx < jointCount; jntIdx++) {
            const auto& actualJoint = actual.phases[phaseIdx].joints[jntIdx];
            const auto& expectedJoint = expected.phases[phaseIdx].joints[jntIdx];
            ASSERT_ELEMENTS_NEAR(actualJoint.translation, expectedJoint.translation, 3u, 0.0001f);
            ASSERT_NEAR(actualJoint.rotation[0].value, expectedJoint.rotation[0].value, 0.0001f);
            ASSERT_NEAR(actualJoint.rotation[1].value, expectedJoint.rotation[1].value, 0.0001f);
            ASSERT_NEAR(actualJoint.rotation[2].value, expectedJoint.rotation[2].value, 0.0001f);
            ASSERT_ELEMENTS_NEAR(actualJoint.scale, expectedJoint.scale, 3u, 0.0001f);
        }

        if (compareSculpts) {
            ASSERT_EQ(actual.phases[phaseIdx].sculpts.size(), expected.phases[phaseIdx].sculpts.size());
            for (std::size_t si = 0; si < expected.phases[phaseIdx].sculpts.size(); si++) {
                const auto& actualSculpt = actual.phases[phaseIdx].sculpts[si];
                const auto& expectedSculpt = expected.phases[phaseIdx].sculpts[si];
                ASSERT_EQ(actualSculpt.getVertexCount(), expectedSculpt.getVertexCount());
                for (std::uint32_t vi = 0; vi < expectedSculpt.getVertexCount(); vi++) {
                    const auto actualVertex = actualSculpt[vi];
                    const auto expectedVertex = expectedSculpt[vi];
                    ASSERT_ELEMENTS_NEAR(actualVertex, expectedVertex, 3u, 0.0001f);
                }
            }
        }

        const auto& actualBlendShapes = actual.phases[phaseIdx].correctiveBlendShapes;
        const auto& expectedBlendShapes = expected.phases[phaseIdx].correctiveBlendShapes;
        ASSERT_EQ(actualBlendShapes.size(), expectedBlendShapes.size());
        for (std::size_t bi = 0; bi < expectedBlendShapes.size(); bi++) {
            const auto& actualVertexIndices = actualBlendShapes[bi].getVertexIndices();
            const auto& expectedVertexIndices = expectedBlendShapes[bi].getVertexIndices();
            ASSERT_ELEMENTS_AND_SIZE_EQ(actualVertexIndices, expectedVertexIndices);

            const auto& actualDeltas = actualBlendShapes[bi].getDeltas();
            const auto& expectedDeltas = expectedBlendShapes[bi].getDeltas();
            ASSERT_EQ(actualDeltas.size(), expectedDeltas.size());
            for (std::size_t vi = 0; vi < actualDeltas.size(); vi++) {
                const auto actualDelta = actualDeltas[vi];
                const auto expectedDelta = expectedDeltas[vi];
                ASSERT_ELEMENTS_NEAR(actualDelta, expectedDelta, 3u, 0.0001f);
            }
        }
    }
}

}  // namespace dnac2
