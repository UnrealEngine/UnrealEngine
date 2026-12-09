// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "dnactests/Defs.h"
#include "dnactests/types/expressions/Assertions.h"

#include "dnacalib/DNACalib.h"
#include "dnacalib/types/expressions/ExpressionCalculationData.h"
#include "dnacalib/types/expressions/RawCalculationData.h"
#include "dnacalib/types/expressions/functions/AddExpressionFunction.h"

#ifdef _MSC_VER
    #pragma warning(disable : 4503)
#endif

namespace dnac2 {

namespace {

class AddExpressionFunctionTest : public ::testing::Test {
protected:
    void SetUp() override {
        dnac2::RawExpression addendExpression0{&memRes};
        const std::uint16_t addend0Index = 0u;
        const std::uint16_t phaseIndex = 0;
        const float addend0Multiplier = 0.5f;
        addendExpression0.phases.resize(phaseIndex + 1ul);
        addendExpression0.meshIndices = {0u, 1u};
        addendExpression0.deformationTypes = {dnac2::DeformationType::JointsOnly, dnac2::DeformationType::JointsAndBlendShapes};
        addendExpression0.phases[phaseIndex].correctiveBlendShapes.resize(2);

        dnac2::Vector<tdm::fvec3> deltas = {{1.0f, 1.0f, 1.0f}, {2.0f, 2.0f, 2.0f}};
        dnac2::Vector<std::uint32_t> vertexIndices = {1u, 2u};
        addendExpression0.phases[phaseIndex].correctiveBlendShapes[1] = {{vertexIndices.data(), vertexIndices.size()},
                                                                         {deltas.data(), deltas.size()},
                                                                         4u,
                                                                         &memRes};

        addendExpression0.phases[phaseIndex].joints = {
            {{2.0f, 4.0f, 6.0f}, {dnac2::rad{0.0f}, dnac2::rad{0.0f}, dnac2::rad{0.0f}}, {2.0f, 4.0f, 6.0f}},
            {{1.0f, 1.0f, 1.0f}, {dnac2::rad{1.0f}, dnac2::rad{1.0f}, dnac2::rad{1.0f}}, {1.0f, 1.0f, 1.0f}},
            {{2.0f, 2.0f, 2.0f}, {dnac2::rad{2.0f}, dnac2::rad{2.0f}, dnac2::rad{2.0f}}, {2.0f, 2.0f, 2.0f}}};
        dnac2::RawExpression addendExpression1{&memRes};
        const std::uint16_t addend1Index = 1u;
        const float addend1Multiplier = -1.0f;
        addendExpression1.phases.resize(phaseIndex + 1ul);
        addendExpression1.meshIndices = {1u, 2u};
        addendExpression1.deformationTypes = {dnac2::DeformationType::JointsAndBlendShapes, dnac2::DeformationType::JointsOnly};
        addendExpression1.phases[phaseIndex].correctiveBlendShapes.resize(2);

        deltas = {{1.0f, 1.0f, 1.0f}, {2.0f, 2.0f, 2.0f}};
        vertexIndices = {2u, 3u};
        addendExpression1.phases[phaseIndex].correctiveBlendShapes[0] = {{vertexIndices.data(), vertexIndices.size()},
                                                                         {deltas.data(), deltas.size()},
                                                                         4u,
                                                                         &memRes};

        addendExpression1.phases[phaseIndex].joints = {
            {{3.0f, 2.0f, 4.0f}, {dnac2::rad{0.1f}, dnac2::rad{0.2f}, dnac2::rad{0.3f}}, {3.0f, 2.0f, 4.0f}},
            {{0.5f, 0.5f, 0.5f}, {dnac2::rad{0.5f}, dnac2::rad{0.5f}, dnac2::rad{0.5f}}, {0.5f, 0.5f, 0.5f}},
            {{2.0f, 2.0f, 2.0f}, {dnac2::rad{2.0f}, dnac2::rad{2.0f}, dnac2::rad{2.0f}}, {2.0f, 2.0f, 2.0f}}};
        expressions.push_back(addendExpression0);
        expressions.push_back(addendExpression1);
        addendIndices.push_back(addend0Index);
        addendIndices.push_back(addend1Index);
        addendMultipliers.push_back(addend0Multiplier);
        addendMultipliers.push_back(addend1Multiplier);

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
    dnac2::ExpressionCalculationData expressionCalculationData{&memRes};
    dnac2::RawExpression expectedExpression{&memRes};
    dnac2::RawExpression outputExpression{&memRes};
    dnac2::Vector<dnac2::RawExpression> expressions{&memRes};
    dnac2::Vector<float> addendMultipliers{&memRes};
    dnac2::Vector<std::uint16_t> addendIndices{&memRes};
};

}  // namespace

TEST_F(AddExpressionFunctionTest, Calculate) {
    dnac2::AddExpressionFunction addExpressionFunction{{addendIndices.data(), addendIndices.size()},
                                                       {addendMultipliers.data(), addendMultipliers.size()},
                                                       &memRes};
    addExpressionFunction.calculate(expressionCalculationData, {expressions.data(), expressions.size()}, outputExpression);
    assertRawExpressionEQ(outputExpression, expectedExpression);
}

}  // namespace dnac2
