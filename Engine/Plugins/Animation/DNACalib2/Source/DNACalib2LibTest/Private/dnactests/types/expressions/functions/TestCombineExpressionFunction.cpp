// Copyright Epic Games, Inc. All Rights Reserved.

#include "dnactests/Defs.h"
#include "dnactests/types/expressions/Assertions.h"

#include "dnacalib/DNACalib.h"
#include "dnacalib/types/expressions/ExpressionCalculationData.h"
#include "dnacalib/types/expressions/RawCalculationData.h"
#include "dnacalib/types/expressions/functions/CombineExpressionFunction.h"
#include "dnacalib/types/expressions/functions/DivideExpressionFunction.h"

#ifdef _MSC_VER
    #pragma warning(disable : 4503)
#endif

namespace dnac2 {

namespace {

class CombineExpressionFunctionTest : public ::testing::Test {
protected:
    void SetUp() override {
        const std::uint16_t phaseIndex = 0;
        sourceExpressionIndex = 0u;
        sourceExpression.phases.resize(phaseIndex + 1ul);
        sourceExpression.meshIndices = {2u, 3u};
        sourceExpression.deformationTypes = {dnac2::DeformationType::JointsAndBlendShapes, dnac2::DeformationType::JointsOnly};
        sourceExpression.phases[phaseIndex].correctiveBlendShapes.resize(2);
        sourceExpression.phases[phaseIndex].sculpts.resize(1);

        dnac2::Vector<tdm::fvec3> deltas = {{0.3f, 0.4f, 0.5f}, {0.6f, 2.0f, 0.0f}, {2.0f, 1.0f, 1.0f}, {0.5f, 1.0f, 0.4f}};
        dnac2::Vector<std::uint32_t> vertexIndices = {5u, 7u, 11u, 12u};
        sourceExpression.phases[phaseIndex].correctiveBlendShapes[0] = {{vertexIndices.data(), vertexIndices.size()},
                                                                        {deltas.data(), deltas.size()},
                                                                        14u,
                                                                        &memRes};

        sourceExpression.phases[phaseIndex].joints = {
            {{0.0f, 0.0f, 0.0f}, {dnac2::rad{0.0f}, dnac2::rad{0.0f}, dnac2::rad{0.0f}}, {0.0f, 0.0f, 0.0f}},
            {{1.0f, 1.0f, 1.0f}, {dnac2::rad{1.0f}, dnac2::rad{1.0f}, dnac2::rad{1.0f}}, {1.0f, 1.0f, 1.0f}},
            {{2.0f, 2.0f, 2.0f}, {dnac2::rad{2.0f}, dnac2::rad{2.0f}, dnac2::rad{2.0f}}, {2.0f, 2.0f, 2.0f}},
            {{3.0f, 3.0f, 3.0f}, {dnac2::rad{3.0f}, dnac2::rad{3.0f}, dnac2::rad{3.0f}}, {3.0f, 3.0f, 3.0f}},
            {{4.0f, 4.0f, 4.0f}, {dnac2::rad{4.0f}, dnac2::rad{4.0f}, dnac2::rad{4.0f}}, {4.0f, 4.0f, 4.0f}},
            {{0.0f, 0.0f, 0.0f}, {dnac2::rad{0.0f}, dnac2::rad{0.0f}, dnac2::rad{0.0f}}, {1.0f, 1.0f, 1.0f}}};

        sourceExpression.phases[phaseIndex].sculpts[0] = dnac2::Mesh{{{0.55f, 0.55f, 0.55f},
                                                                      {3.7f, 3.7f, 3.7f},
                                                                      {2.0f, 2.0f, 2.0f},
                                                                      {4.0f, 4.0f, 4.0f},
                                                                      {1.5f, 1.5f, 1.5f},
                                                                      {1.274169f, 1.23103f, 0.857919f},
                                                                      {3.7f, 3.7f, 3.7f},
                                                                      {2.517652f, 6.868909f, -1.907142f},
                                                                      {4.0f, 4.0f, 4.0f},
                                                                      {1.5f, 1.5f, 1.5f},
                                                                      {0.55f, 0.55f, 0.55f},
                                                                      {7.208048f, 5.087503f, 12.894134f},
                                                                      {3.543883f, 4.24860f, -0.291336f},
                                                                      {4.0f, 4.0f, 4.0f}}};

        splitMapIndicesL = {0u, 2u};
        splitJointIndicesL = {0u, 2u, 3u};
        splitMapIndicesR = {1u, 3u};
        splitJointIndicesR = {1u, 2u, 4u};
        expressionCalculationData.rotationSequence = tdm::rot_seq::xyz;
        expressionCalculationData.rotationSigns =
            tdm::rot_sign{tdm::rot_dir::positive, tdm::rot_dir::positive, tdm::rot_dir::positive};
        expressionCalculationData.splitMaps.resize(4);
        expressionCalculationData.splitMaps[0].meshIndex = 2u;
        expressionCalculationData.splitMaps[0]
            .weights = {0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.7f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f};
        expressionCalculationData.splitMaps[1].meshIndex = 2u;
        expressionCalculationData.splitMaps[1]
            .weights = {0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.5f, 1.0f, 0.0f};

        // These two are supposed to represent accidentally added split maps for a joints only mesh
        expressionCalculationData.splitMaps[2].meshIndex = 3u;
        expressionCalculationData.splitMaps[2]
            .weights = {0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.7f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f};
        expressionCalculationData.splitMaps[3].meshIndex = 3u;
        expressionCalculationData.splitMaps[3]
            .weights = {0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.5f, 1.0f, 0.0f};

        expressionCalculationData.splitJoints = {
            {0u, 1.0f, dnac2::rad3{dnac2::rad{0.1f}, dnac2::rad{0.2f}, dnac2::rad{0.3f}}},
            {1u, 1.0f, dnac2::rad3{dnac2::rad{-0.1f}, dnac2::rad{-0.2f}, dnac2::rad{-0.3f}}},
            {2u, 0.5f, dnac2::rad3{dnac2::rad{0.0f}, dnac2::rad{0.0f}, dnac2::rad{0.5f}}},
            {3u, 0.0f, dnac2::rad3{dnac2::rad{0.0f}, dnac2::rad{0.0f}, dnac2::rad{0.0f}}},
            {3u, 1.0f, dnac2::rad3{dnac2::rad{0.0f}, dnac2::rad{0.0f}, dnac2::rad{0.0f}}},
        };
        expressionCalculationData.jointGroups.push_back({1u, 2u});
        expressionCalculationData.jointGroups.push_back({3u, 4u});
        expressionCalculationData.jointGroups.push_back({0u});
        expressionCalculationData.jointGroups.push_back({5u});

        expressionCalculationData.neutralJoints.resize(1u);
        expressionCalculationData.neutralMeshes.resize(1u);

        auto& neutralJoints = expressionCalculationData.neutralJoints.back().data;
        neutralJoints.resize(
            6u,
            dnac2::Joint{expressionCalculationData.rotationSequence, expressionCalculationData.rotationSigns, &memRes});
        expressionCalculationData.neutralJoints.back().expressionCount = 4;

        auto& neutralMeshes = expressionCalculationData.neutralMeshes.back().data;
        neutralMeshes.resize(4);
        neutralMeshes[0] = dnac2::Mesh{5u, &memRes};
        neutralMeshes[1] = dnac2::Mesh{1u, &memRes};
        neutralMeshes[2] = dnac2::Mesh{14u, &memRes};
        neutralMeshes[3] = dnac2::Mesh{5u, &memRes};
        expressionCalculationData.neutralMeshes.back().expressionCount = 4;

        expressionCalculationData.skinWeights.resize(1u);
        auto& skinWeights = expressionCalculationData.skinWeights.back().data;
        // per mesh, per vertex, per joint
        skinWeights = {{// mesh 0
                        {{0.45f, 0}, {0.55f, 1}},
                        {{0.3f, 3}, {0.7f, 4}},
                        {{1.0f, 2}},
                        {{1.0f, 4}},
                        {{0.25f, 0}, {0.75f, 2}}},
                       {// mesh 1
                        {}},
                       {// mesh 2
                        {{0.45f, 0}, {0.55f, 1}},
                        {{0.3f, 3}, {0.7f, 4}},
                        {{1.0f, 2}},
                        {{1.0f, 4}},
                        {{0.25f, 0}, {0.75f, 2}},
                        {{0.45f, 0}, {0.55f, 1}},
                        {{0.3f, 3}, {0.7f, 4}},
                        {{1.0f, 2}},
                        {{1.0f, 4}},
                        {{0.25f, 0}, {0.75f, 2}},
                        {{0.45f, 0}, {0.55f, 1}},
                        {{0.3f, 3}, {0.7f, 4}},
                        {{1.0f, 2}},
                        {{1.0f, 4}}},
                       {// mesh 3
                        {{0.45f, 0}, {0.55f, 1}},
                        {{0.3f, 3}, {0.7f, 4}},
                        {{1.0f, 2}},
                        {{1.0f, 4}},
                        {{0.25f, 0}, {0.75f, 2}}}};
        auto& skinWeightsExpressionCount = expressionCalculationData.skinWeights.back().expressionCount;
        skinWeightsExpressionCount = 4;
    }

protected:
    dnac2::DefaultMemoryResource memRes;
    std::uint16_t sourceExpressionIndex;
    dnac2::Vector<std::uint16_t> splitMapIndicesL;
    dnac2::Vector<std::uint16_t> splitJointIndicesL;
    dnac2::Vector<std::uint16_t> splitMapIndicesR;
    dnac2::Vector<std::uint16_t> splitJointIndicesR;
    dnac2::ExpressionCalculationData expressionCalculationData{&memRes};
    dnac2::RawExpression sourceExpression{&memRes};
};

}  // namespace

TEST_F(CombineExpressionFunctionTest, Calculate) {
    const std::uint16_t phaseIndex = 0;
    dnac2::DivideExpressionFunction divideExpressionFunctionL{sourceExpressionIndex,
                                                              dnac2::ConstArrayView<std::uint16_t>{splitMapIndicesL},
                                                              dnac2::ConstArrayView<std::uint16_t>{splitJointIndicesL},
                                                              &memRes};
    dnac2::RawExpression derivedExpressionL{&memRes};
    derivedExpressionL.phases.resize(phaseIndex + 1ul);
    derivedExpressionL.meshIndices = {2u, 3u};
    derivedExpressionL.deformationTypes = {dnac2::DeformationType::JointsAndBlendShapes, dnac2::DeformationType::JointsOnly};
    divideExpressionFunctionL.calculate(expressionCalculationData, {&sourceExpression, 1u}, derivedExpressionL);

    dnac2::DivideExpressionFunction divideExpressionFunctionR{sourceExpressionIndex,
                                                              dnac2::ConstArrayView<std::uint16_t>{splitMapIndicesR},
                                                              dnac2::ConstArrayView<std::uint16_t>{splitJointIndicesR},
                                                              &memRes};
    dnac2::RawExpression derivedExpressionR{&memRes};
    derivedExpressionR.phases.resize(phaseIndex + 1ul);
    derivedExpressionR.meshIndices = {2u, 3u};
    derivedExpressionR.deformationTypes = {dnac2::DeformationType::JointsAndBlendShapes, dnac2::DeformationType::JointsOnly};
    divideExpressionFunctionR.calculate(expressionCalculationData, {&sourceExpression, 1u}, derivedExpressionR);

    dnac2::Vector<dnac2::RawExpression> derivedExpressions{derivedExpressionL, derivedExpressionR};
    dnac2::RawExpression outputExpression{&memRes};
    outputExpression.phases.resize(phaseIndex + 1ul);
    outputExpression.meshIndices = {2u, 3u};
    outputExpression.deformationTypes = {dnac2::DeformationType::JointsAndBlendShapes, dnac2::DeformationType::JointsOnly};
    std::uint16_t derivedExpressionLIndex = 0u;
    std::uint16_t derivedExpressionRIndex = 1u;

    dnac2::CombineExpressionFunction combineExpressionFunction{&memRes};
    combineExpressionFunction.setDerivedExpression(derivedExpressionLIndex,
                                                   dnac2::ConstArrayView<std::uint16_t>{splitMapIndicesL},
                                                   dnac2::ConstArrayView<std::uint16_t>{splitJointIndicesL});
    combineExpressionFunction.setDerivedExpression(derivedExpressionRIndex,
                                                   dnac2::ConstArrayView<std::uint16_t>{splitMapIndicesR},
                                                   dnac2::ConstArrayView<std::uint16_t>{splitJointIndicesR});
    combineExpressionFunction.calculate(expressionCalculationData,
                                        {derivedExpressions.data(), derivedExpressions.size()},
                                        outputExpression);
    assertRawExpressionEQ(outputExpression, sourceExpression, false);

    // Make sure an empty corrective blend shape remain in place of the joints only mesh
    ASSERT_EQ(outputExpression.phases[phaseIndex].correctiveBlendShapes[1].getMeshVertexCount(), 0u);
}

}  // namespace dnac2
