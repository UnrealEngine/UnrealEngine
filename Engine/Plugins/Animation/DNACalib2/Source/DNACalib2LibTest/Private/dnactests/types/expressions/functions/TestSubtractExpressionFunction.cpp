// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "dnactests/Defs.h"
#include "dnactests/types/expressions/Assertions.h"

#include "dnacalib/DNACalib.h"
#include "dnacalib/types/expressions/ExpressionCalculationData.h"
#include "dnacalib/types/expressions/RawCalculationData.h"
#include "dnacalib/types/expressions/functions/SubtractExpressionFunction.h"

#ifdef _MSC_VER
    #pragma warning(disable : 4503)
#endif

namespace dnac2 {

namespace {

class SubtractExpressionFunctionTest : public ::testing::Test {
protected:
    void SetUp() override {
        const std::uint16_t phaseIndex = 0;
        minuendExpressionIndex = 0u;
        minuendExpressionMultiplier = 0.5f;
        minuendExpression.phases.resize(phaseIndex + 1ul);
        minuendExpression.meshIndices = {0u, 1u};
        minuendExpression.phases[phaseIndex].correctiveBlendShapes.resize(2);
        dnac2::Vector<tdm::fvec3> deltas = {{1.0f, 1.0f, 1.0f}, {2.0f, 2.0f, 2.0f}};
        dnac2::Vector<std::uint32_t> vertexIndices = {1u, 2u};
        minuendExpression.phases[phaseIndex].correctiveBlendShapes[1] = {{vertexIndices.data(), vertexIndices.size()},
                                                                         {deltas.data(), deltas.size()},
                                                                         4u,
                                                                         &memRes};

        minuendExpression.phases[phaseIndex].joints = {
            {{2.0f, 4.0f, 6.0f}, {dnac2::rad{0.0f}, dnac2::rad{0.0f}, dnac2::rad{0.0f}}, {2.0f, 4.0f, 6.0f}},
            {{1.0f, 1.0f, 1.0f}, {dnac2::rad{1.0f}, dnac2::rad{1.0f}, dnac2::rad{1.0f}}, {1.0f, 1.0f, 1.0f}},
            {{2.0f, 2.0f, 2.0f}, {dnac2::rad{2.0f}, dnac2::rad{2.0f}, dnac2::rad{2.0f}}, {2.0f, 2.0f, 2.0f}}};
        subtrahendExpressionIndex = 1u;
        subtrahendExpressionMultiplier = 1.0f;
        subtrahendExpression.phases.resize(phaseIndex + 1ul);
        subtrahendExpression.meshIndices = {1u, 2u};
        subtrahendExpression.phases[phaseIndex].correctiveBlendShapes.resize(2);

        deltas = {{1.0f, 1.0f, 1.0f}, {2.0f, 2.0f, 2.0f}};
        vertexIndices = {2u, 3u};
        subtrahendExpression.phases[phaseIndex].correctiveBlendShapes[0] = {{vertexIndices.data(), vertexIndices.size()},
                                                                            {deltas.data(), deltas.size()},
                                                                            4u,
                                                                            &memRes};

        subtrahendExpression.phases[phaseIndex].joints = {
            {{3.0f, 2.0f, 4.0f}, {dnac2::rad{0.1f}, dnac2::rad{0.2f}, dnac2::rad{0.3f}}, {3.0f, 2.0f, 4.0f}},
            {{0.5f, 0.5f, 0.5f}, {dnac2::rad{0.5f}, dnac2::rad{0.5f}, dnac2::rad{0.5f}}, {0.5f, 0.5f, 0.5f}},
            {{2.0f, 2.0f, 2.0f}, {dnac2::rad{2.0f}, dnac2::rad{2.0f}, dnac2::rad{2.0f}}, {2.0f, 2.0f, 2.0f}}};
        expressions.push_back(minuendExpression);
        expressions.push_back(subtrahendExpression);

        expectedExpression.phases.resize(phaseIndex + 1ul);
        expectedExpression.meshIndices = {0u, 1u, 2u};
        expectedExpression.deformationTypes = {dnac2::DeformationType::JointsOnly,
                                               dnac2::DeformationType::JointsAndBlendShapes,
                                               dnac2::DeformationType::JointsOnly};
        expectedExpression.phases[phaseIndex].correctiveBlendShapes.resize(3);

        deltas = {{0.5f, 0.5f, 0.5f}, {-2.0f, -2.0f, -2.0f}};
        vertexIndices = {1u, 3u};
        expectedExpression.phases[phaseIndex].correctiveBlendShapes[1] = {{vertexIndices.data(), vertexIndices.size()},
                                                                          {deltas.data(), deltas.size()},
                                                                          4u,
                                                                          &memRes};

        expectedExpression.phases[phaseIndex].joints = {
            {{-2.0f, 0.0f, -1.0f}, {dnac2::rad{-0.1f}, dnac2::rad{-0.2f}, dnac2::rad{-0.3f}}, {-2.0f, 0.0f, -1.0f}},
            {{0.0f, 0.0f, 0.0f}, {dnac2::rad{0.0f}, dnac2::rad{0.0f}, dnac2::rad{0.0f}}, {0.0f, 0.0f, 0.0f}},
            {{-1.0f, -1.0f, -1.0f}, {dnac2::rad{-1.0f}, dnac2::rad{-1.0f}, dnac2::rad{-1.0f}}, {-1.0f, -1.0f, -1.0f}}};

        expressionCalculationData.rotationSequence = tdm::rot_seq::xyz;
        expressionCalculationData.rotationSigns =
            tdm::rot_sign{tdm::rot_dir::positive, tdm::rot_dir::positive, tdm::rot_dir::positive};
        expressionCalculationData.splitJoints = {{0u, 0.5f, dnac2::rad3{dnac2::rad{0.1f}, dnac2::rad{0.2f}, dnac2::rad{0.3f}}}};
        expressionCalculationData.jointGroups.push_back({1u, 2u});
        expressionCalculationData.neutralJoints.resize(1u);
        expressionCalculationData.neutralMeshes.resize(1u);

        auto& neutralJoints = expressionCalculationData.neutralJoints.back().data;
        neutralJoints.resize(
            3u,
            dnac2::Joint{expressionCalculationData.rotationSequence, expressionCalculationData.rotationSigns, &memRes});
        auto& neutralJointsExpressionCount = expressionCalculationData.neutralJoints.back().expressionCount;
        neutralJointsExpressionCount = 4;

        auto& neutralMeshes = expressionCalculationData.neutralMeshes.back().data;
        neutralMeshes.resize(3u);
        neutralMeshes[1] = dnac2::Mesh{4u, &memRes};
        auto& neutralMeshesExpressionCount = expressionCalculationData.neutralMeshes.back().expressionCount;
        neutralMeshesExpressionCount = 4;

        outputExpression.phases.resize(phaseIndex + 1ul);
        outputExpression.meshIndices = {0u, 1u, 2u};
        outputExpression.deformationTypes = {dnac2::DeformationType::JointsOnly,
                                             dnac2::DeformationType::JointsAndBlendShapes,
                                             dnac2::DeformationType::JointsOnly};
    }

protected:
    dnac2::DefaultMemoryResource memRes;
    std::uint16_t minuendExpressionIndex;
    std::uint16_t subtrahendExpressionIndex;
    float minuendExpressionMultiplier;
    float subtrahendExpressionMultiplier;
    dnac2::ExpressionCalculationData expressionCalculationData{&memRes};
    dnac2::RawExpression minuendExpression{&memRes};
    dnac2::RawExpression subtrahendExpression{&memRes};
    dnac2::RawExpression expectedExpression{&memRes};
    dnac2::RawExpression outputExpression{&memRes};
    dnac2::Vector<dnac2::RawExpression> expressions{&memRes};
};

}  // namespace

TEST_F(SubtractExpressionFunctionTest, Calculate) {
    dnac2::SubtractExpressionFunction subtractExpressionFunction{minuendExpressionIndex,
                                                                 subtrahendExpressionIndex,
                                                                 minuendExpressionMultiplier,
                                                                 subtrahendExpressionMultiplier};
    subtractExpressionFunction.calculate(expressionCalculationData, {expressions.data(), expressions.size()}, outputExpression);
    assertRawExpressionEQ(outputExpression, expectedExpression);
}

}  // namespace dnac2
