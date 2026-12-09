// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "dnactests/Defs.h"
#include "dnactests/types/expressions/Assertions.h"

#include "dnacalib/DNACalib.h"
#include "dnacalib/types/expressions/ExpressionCalculationData.h"
#include "dnacalib/types/expressions/RawCalculationData.h"
#include "dnacalib/types/expressions/functions/DivideExpressionFunction.h"

#ifdef _MSC_VER
    #pragma warning(disable : 4503)
#endif

namespace dnac2 {

namespace {

constexpr std::uint16_t phaseIndex = 0;

class DivideExpressionFunctionTest : public ::testing::Test {
protected:
    void SetUp() override {
        sourceExpressionIndex = 0u;
        sourceExpression.phases.resize(phaseIndex + 1ul);
        sourceExpression.meshIndices = {0u, 1u};
        sourceExpression.deformationTypes = {dnac2::DeformationType::JointsAndBlendShapes, dnac2::DeformationType::JointsOnly};
        sourceExpression.phases[phaseIndex].correctiveBlendShapes.resize(2);

        dnac2::Vector<tdm::fvec3> deltas = {{1.0f, 1.0f, 1.0f}, {2.0f, 2.0f, 2.0f}};
        dnac2::Vector<std::uint32_t> vertexIndices = {1u, 2u};
        sourceExpression.phases[phaseIndex].correctiveBlendShapes[0] = {{vertexIndices.data(), vertexIndices.size()},
                                                                        {deltas.data(), deltas.size()},
                                                                        3u,
                                                                        &memRes};

        sourceExpression.phases[phaseIndex].joints = {
            {{2.3f, 3.2f, 2.2f}, {dnac2::rad{0.1f}, dnac2::rad{0.2f}, dnac2::rad{0.3f}}, {0.0f, 0.0f, 0.0f}},
            {{1.0f, 1.0f, 1.0f}, {dnac2::rad{1.0f}, dnac2::rad{1.0f}, dnac2::rad{1.0f}}, {1.0f, 1.0f, 1.0f}},
            {{2.0f, 2.0f, 2.0f}, {dnac2::rad{2.0f}, dnac2::rad{2.0f}, dnac2::rad{2.0f}}, {2.0f, 2.0f, 2.0f}}};

        expectedExpression.phases.resize(phaseIndex + 1ul);
        expectedExpression.meshIndices = {0u, 1u};
        expectedExpression.deformationTypes = {dnac2::DeformationType::JointsAndBlendShapes, dnac2::DeformationType::JointsOnly};
        expectedExpression.phases[phaseIndex].correctiveBlendShapes.resize(2);

        deltas = {{0.14f, 0.14f, 0.14f}};
        vertexIndices = {1u};
        expectedExpression.phases[phaseIndex].correctiveBlendShapes[0] = {{vertexIndices.data(), vertexIndices.size()},
                                                                          {deltas.data(), deltas.size()},
                                                                          3u,
                                                                          &memRes};

        expectedExpression.phases[phaseIndex].joints = {
            {{0.0f, 0.0f, 0.0f}, {dnac2::rad{0.0f}, dnac2::rad{0.0f}, dnac2::rad{0.0f}}, {0.0f, 0.0f, 0.0f}},
            {{0.5f, 0.5f, 0.5f}, {dnac2::rad{0.6f}, dnac2::rad{0.7f}, dnac2::rad{0.8f}}, {0.5f, 0.5f, 0.5f}},
            {{1.0f, 1.0f, 1.0f}, {dnac2::rad{1.1f}, dnac2::rad{1.2f}, dnac2::rad{1.3f}}, {1.0f, 1.0f, 1.0f}}};

        splitMapIndices = {0u, 1u, 2u, 3u};
        splitJointIndices = {0u};
        expressionCalculationData.splitMaps.resize(4);
        expressionCalculationData.splitMaps[0].meshIndex = 0u;
        expressionCalculationData.splitMaps[0].weights = {1.0f, 0.7f, 0.0f, 0.5f};
        expressionCalculationData.splitMaps[1].meshIndex = 0u;
        expressionCalculationData.splitMaps[1].weights = {0.0f, 0.2f, 0.0f, 0.0f};
        // Accidentally present split maps for joints only mesh
        expressionCalculationData.splitMaps[2].meshIndex = 1u;
        expressionCalculationData.splitMaps[2].weights = {1.0f, 0.7f, 0.0f, 0.5f};
        expressionCalculationData.splitMaps[3].meshIndex = 1u;
        expressionCalculationData.splitMaps[3].weights = {0.0f, 0.2f, 0.0f, 0.0f};

        expressionCalculationData.splitJoints = {{0u, 0.5f, dnac2::rad3{dnac2::rad{0.1f}, dnac2::rad{0.2f}, dnac2::rad{0.3f}}}};
        expressionCalculationData.jointGroups.push_back({1u, 2u});
        expressionCalculationData.neutralJoints.resize(1u);
        expressionCalculationData.neutralMeshes.resize(1u);

        auto& neutralJoints = expressionCalculationData.neutralJoints.back().data;
        neutralJoints.resize(
            3u,
            dnac2::Joint{expressionCalculationData.rotationSequence, expressionCalculationData.rotationSigns, &memRes});
        auto& neutralJointsExpressionCount = expressionCalculationData.neutralJoints.back().expressionCount;
        neutralJointsExpressionCount = 2;

        auto& neutralMeshes = expressionCalculationData.neutralMeshes.back().data;
        neutralMeshes.resize(2);
        neutralMeshes[0] = dnac2::Mesh{3u, &memRes};
        neutralMeshes[1] = dnac2::Mesh{3u, &memRes};
        auto& neutralMeshesExpressionCount = expressionCalculationData.neutralMeshes.back().expressionCount;
        neutralMeshesExpressionCount = 2;
    }

protected:
    dnac2::DefaultMemoryResource memRes;
    std::uint16_t sourceExpressionIndex;
    dnac2::Vector<std::uint16_t> splitMapIndices;
    dnac2::Vector<std::uint16_t> splitJointIndices;
    dnac2::ExpressionCalculationData expressionCalculationData{&memRes};
    dnac2::RawExpression sourceExpression{&memRes};
    dnac2::RawExpression expectedExpression{&memRes};
};

}  // namespace

TEST_F(DivideExpressionFunctionTest, Calculate) {
    dnac2::DivideExpressionFunction divideExpressionFunction{sourceExpressionIndex,
                                                             dnac2::ConstArrayView<std::uint16_t>{splitMapIndices},
                                                             dnac2::ConstArrayView<std::uint16_t>{splitJointIndices},
                                                             &memRes};
    dnac2::RawExpression outputExpression{&memRes};
    outputExpression.phases.resize(phaseIndex + 1ul);
    outputExpression.meshIndices = {0u, 1u};
    outputExpression.deformationTypes = {dnac2::DeformationType::JointsAndBlendShapes, dnac2::DeformationType::JointsOnly};
    divideExpressionFunction.calculate(expressionCalculationData, {&sourceExpression, 1u}, outputExpression);
    assertRawExpressionEQ(outputExpression, expectedExpression);
}

TEST_F(DivideExpressionFunctionTest, BlendShapesOnlyExpression) {
    dnac2::DivideExpressionFunction divideExpressionFunction{sourceExpressionIndex,
                                                             dnac2::ConstArrayView<std::uint16_t>{splitMapIndices},
                                                             dnac2::ConstArrayView<std::uint16_t>{splitJointIndices},
                                                             &memRes};
    dnac2::RawExpression outputExpression{&memRes};
    outputExpression.phases.resize(phaseIndex + 1ul);
    outputExpression.meshIndices = {0u, 1u};
    outputExpression.deformationTypes = {dnac2::DeformationType::BlendShapesOnly, dnac2::DeformationType::BlendShapesOnly};
    divideExpressionFunction.calculate(expressionCalculationData, {&sourceExpression, 1u}, outputExpression);
    ASSERT_EQ(outputExpression.phases[phaseIndex].joints.size(), 0u);
}

TEST_F(DivideExpressionFunctionTest, JointsOnlyExpression) {
    dnac2::DivideExpressionFunction divideExpressionFunction{sourceExpressionIndex,
                                                             dnac2::ConstArrayView<std::uint16_t>{splitMapIndices},
                                                             dnac2::ConstArrayView<std::uint16_t>{splitJointIndices},
                                                             &memRes};
    dnac2::RawExpression outputExpression{&memRes};
    outputExpression.phases.resize(phaseIndex + 1ul);
    outputExpression.meshIndices = {0u, 1u};
    outputExpression.deformationTypes = {dnac2::DeformationType::JointsOnly, dnac2::DeformationType::JointsOnly};
    divideExpressionFunction.calculate(expressionCalculationData, {&sourceExpression, 1u}, outputExpression);
    for (const auto& cbs : outputExpression.phases[phaseIndex].correctiveBlendShapes) {
        ASSERT_EQ(cbs.getDeltas().size(), 0u);
        ASSERT_EQ(cbs.getVertexIndices().size(), 0u);
    }
}

}  // namespace dnac2
