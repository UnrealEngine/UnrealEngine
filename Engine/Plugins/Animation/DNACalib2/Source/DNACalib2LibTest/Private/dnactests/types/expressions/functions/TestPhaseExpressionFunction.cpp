// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "dnactests/Defs.h"
#include "dnactests/types/expressions/Assertions.h"

#include "dnacalib/DNACalib.h"
#include "dnacalib/types/expressions/ExpressionCalculationData.h"
#include "dnacalib/types/expressions/RawCalculationData.h"
#include "dnacalib/types/expressions/functions/PhaseExpressionFunction.h"
#include <cstdint>

#ifdef _MSC_VER
    #pragma warning(disable : 4503)
#endif

namespace dnac2 {

namespace {

class PhaseExpressionFunctionTest : public ::testing::Test {
protected:
    void SetUp() override {
        dnac2::RawExpression phaseExpression0{&memRes};
        dnac2::RawExpression phaseExpression1{&memRes};
        dnac2::RawExpression phaseExpression2{&memRes};
        const std::uint16_t phaseCount = 3;

        outputExpression.phases.resize(phaseCount);
        outputExpression.meshIndices = {0u, 1u};
        outputExpression.deformationTypes = {dnac2::DeformationType::JointsOnly, dnac2::DeformationType::JointsAndBlendShapes};

        phaseExpression0.phases.resize(phaseIndex + 1ul);
        phaseExpression0.meshIndices = {0u, 1u};
        phaseExpression0.deformationTypes = {dnac2::DeformationType::JointsOnly, dnac2::DeformationType::JointsAndBlendShapes};
        phaseExpression0.phases[phaseIndex].correctiveBlendShapes.resize(2);

        dnac2::Vector<tdm::fvec3> deltas = {{1.0f, 1.0f, 1.0f}, {2.0f, 2.0f, 2.0f}};
        dnac2::Vector<std::uint32_t> vertexIndices = {1u, 2u};
        phaseExpression0.phases[phaseIndex].correctiveBlendShapes[1] = {{vertexIndices.data(), vertexIndices.size()},
                                                                        {deltas.data(), deltas.size()},
                                                                        4u,
                                                                        &memRes};

        phaseExpression0.phases[phaseIndex].joints = {
            {{2.0f, 4.0f, 6.0f}, {dnac2::rad{0.0f}, dnac2::rad{0.0f}, dnac2::rad{0.0f}}, {2.0f, 4.0f, 6.0f}},
            {{1.0f, 1.0f, 1.0f}, {dnac2::rad{1.0f}, dnac2::rad{1.0f}, dnac2::rad{1.0f}}, {1.0f, 1.0f, 1.0f}},
            {{2.0f, 2.0f, 2.0f}, {dnac2::rad{2.0f}, dnac2::rad{2.0f}, dnac2::rad{2.0f}}, {2.0f, 2.0f, 2.0f}}};

        phaseExpression1.phases.resize(phaseIndex + 1ul);
        phaseExpression1.meshIndices = {0u, 1u};
        phaseExpression1.deformationTypes = {dnac2::DeformationType::JointsOnly, dnac2::DeformationType::JointsAndBlendShapes};
        phaseExpression1.phases[phaseIndex].correctiveBlendShapes.resize(2);

        deltas = {{2.0f, 3.0f, 4.0f}, {5.0f, 6.0f, 7.0f}};
        vertexIndices = {2u, 3u};
        phaseExpression1.phases[phaseIndex].correctiveBlendShapes[1] = {{vertexIndices.data(), vertexIndices.size()},
                                                                        {deltas.data(), deltas.size()},
                                                                        4u,
                                                                        &memRes};

        phaseExpression1.phases[phaseIndex].joints = {
            {{3.0f, 2.0f, 4.0f}, {dnac2::rad{0.1f}, dnac2::rad{0.2f}, dnac2::rad{0.3f}}, {3.0f, 2.0f, 4.0f}},
            {{0.5f, 0.5f, 0.5f}, {dnac2::rad{0.5f}, dnac2::rad{0.5f}, dnac2::rad{0.5f}}, {0.5f, 0.5f, 0.5f}},
            {{2.0f, 2.0f, 2.0f}, {dnac2::rad{2.0f}, dnac2::rad{2.0f}, dnac2::rad{2.0f}}, {2.0f, 2.0f, 2.0f}}};

        phaseExpression2.phases.resize(phaseIndex + 1ul);
        phaseExpression2.meshIndices = {0u, 1u};
        phaseExpression2.deformationTypes = {dnac2::DeformationType::JointsOnly, dnac2::DeformationType::JointsAndBlendShapes};
        phaseExpression2.phases[phaseIndex].correctiveBlendShapes.resize(2);

        deltas = {{1.4f, 1.3f, 1.5f}, {1.0f, 3.0f, 4.0f}};
        vertexIndices = {0u, 2u};
        phaseExpression2.phases[phaseIndex].correctiveBlendShapes[1] = {{vertexIndices.data(), vertexIndices.size()},
                                                                        {deltas.data(), deltas.size()},
                                                                        4u,
                                                                        &memRes};

        phaseExpression2.phases[phaseIndex].joints = {
            {{0.0f, 2.0f, 3.0f}, {dnac2::rad{1.0f}, dnac2::rad{0.2f}, dnac2::rad{2.0f}}, {1.0f, 1.0f, 1.0f}},
            {{1.5f, 1.0f, 2.5f}, {dnac2::rad{1.0f}, dnac2::rad{1.0f}, dnac2::rad{1.5f}}, {2.0f, 2.0f, 2.0f}},
            {{2.4f, 4.0f, 1.2f}, {dnac2::rad{3.0f}, dnac2::rad{1.0f}, dnac2::rad{5.0f}}, {3.0f, 3.0f, 3.0f}}};

        expressions.push_back(outputExpression);
        expressions.push_back(phaseExpression0);
        expressions.push_back(phaseExpression1);
        expressions.push_back(phaseExpression2);

        expectedExpression.phases.resize(phaseCount);
        expectedExpression.meshIndices = {0u, 1u};
        expectedExpression.deformationTypes = {dnac2::DeformationType::JointsOnly, dnac2::DeformationType::JointsAndBlendShapes};
        expectedExpression.phases[phase0Index].joints = phaseExpression0.phases[phaseIndex].joints;
        expectedExpression.phases[phase0Index].correctiveBlendShapes = phaseExpression0.phases[phaseIndex].correctiveBlendShapes;
        expectedExpression.phases[phase1Index].joints = phaseExpression1.phases[phaseIndex].joints;
        expectedExpression.phases[phase1Index].correctiveBlendShapes = phaseExpression1.phases[phaseIndex].correctiveBlendShapes;
        expectedExpression.phases[phase2Index].joints = phaseExpression2.phases[phaseIndex].joints;
        expectedExpression.phases[phase2Index].correctiveBlendShapes = phaseExpression2.phases[phaseIndex].correctiveBlendShapes;
    }

protected:
    dnac2::DefaultMemoryResource memRes;
    dnac2::ExpressionCalculationData expressionCalculationData{&memRes};
    dnac2::RawExpression expectedExpression{&memRes};
    dnac2::RawExpression outputExpression{&memRes};
    dnac2::Vector<dnac2::RawExpression> expressions{&memRes};
    const uint16_t phase0Index{0};
    const uint16_t phase1Index{1};
    const uint16_t phase2Index{2};
    const std::uint16_t phaseIndex{0};
};

}  // namespace

TEST_F(PhaseExpressionFunctionTest, Calculate) {
    dnac2::PhaseExpressionFunction phaseExpressionFunction{&memRes};
    phaseExpressionFunction.addPhaseExpression(static_cast<std::uint16_t>(phase0Index + 1u), phaseIndex, phase0Index);
    phaseExpressionFunction.addPhaseExpression(static_cast<std::uint16_t>(phase1Index + 1u), phaseIndex, phase1Index);
    phaseExpressionFunction.addPhaseExpression(static_cast<std::uint16_t>(phase2Index + 1u), phaseIndex, phase2Index);

    phaseExpressionFunction.calculate(expressionCalculationData,
                                      dnac2::ConstArrayView<dnac2::RawExpression>{expressions},
                                      outputExpression);
    assertRawExpressionEQ(outputExpression, expectedExpression);
}

}  // namespace dnac2
