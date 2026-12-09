// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "dnactests/Defs.h"
#include "dnactests/types/expressions/Assertions.h"

#include "dnacalib/DNACalib.h"
#include "dnacalib/types/expressions/ExpressionCalculationData.h"
#include "dnacalib/types/expressions/ExpressionUtils.h"
#include "dnacalib/types/expressions/RawCalculationData.h"
#include "dnacalib/types/expressions/functions/SculptToCBSExpressionFunction.h"

#ifdef _MSC_VER
    #pragma warning(disable : 4503)
#endif

namespace dnac2 {

namespace {

class SculptToCBSExpressionFunctionTest : public ::testing::Test {
protected:
    void SetUp() override {
        const std::uint16_t phaseIndex = 0;
        expressionCalculationData.rotationSequence = tdm::rot_seq::xyz;
        expressionCalculationData.rotationSigns =
            tdm::rot_sign{tdm::rot_dir::positive, tdm::rot_dir::positive, tdm::rot_dir::positive};
        expressionCalculationData.neutralJoints.resize(1u);
        expressionCalculationData.neutralMeshes.resize(1u);
        expressionCalculationData.skinWeights.resize(1u);
        auto& neutralJoints = expressionCalculationData.neutralJoints.back().data;
        neutralJoints.reserve(2);
        neutralJoints.emplace_back(
            nullptr,
            std::numeric_limits<std::uint16_t>::max(),
            dnac2::fvec3{0.1f, -0.1f, 0.1f},
            dnac2::rad3{dnac2::rad{dnac2::deg{-0.2f}}, dnac2::rad{dnac2::deg{0.2f}}, dnac2::rad{dnac2::deg{0.2f}}},
            expressionCalculationData.rotationSequence,
            expressionCalculationData.rotationSigns);
        neutralJoints.emplace_back(
            &neutralJoints[0],
            static_cast<std::uint16_t>(0),
            dnac2::fvec3{0.0f, 0.0f, 0.0f},
            dnac2::rad3{dnac2::rad{dnac2::deg{0.2f}}, dnac2::rad{dnac2::deg{0.2f}}, dnac2::rad{dnac2::deg{0.2f}}},
            expressionCalculationData.rotationSequence,
            expressionCalculationData.rotationSigns);
        neutralJoints[0].setName("joint_1");
        neutralJoints[1].setName("joint_2");

        auto& neutralMeshes = expressionCalculationData.neutralMeshes.back().data;
        neutralMeshes.resize(4u);
        neutralMeshes[2] =
            dnac2::Mesh{{{4.0f, 4.0f, 4.0f}, {3.0f, 3.0f, 3.0f}, {2.0f, 2.0f, 2.0f}, {-1.0f, -1.0f, -1.0f}}, &memRes};
        neutralMeshes[3] = dnac2::Mesh{{{1.0f, 1.0f, 1.0f}, {2.0f, 2.0f, 2.0f}, {3.0f, 3.0f, 3.0f}, {4.0f, 4.0f, 4.0f}}, &memRes};

        auto& skinWeights = expressionCalculationData.skinWeights.back().data;
        skinWeights.resize(4u);
        skinWeights[2] = {{{{0.5f, 0u}, {0.5f, 1u}}, {{1.0f, 0u}}, {{1.0f, 1u}}, {{1.0f, 1u}}}, &memRes};

        outputExpression.phases.resize(phaseIndex + 1ul);
        outputExpression.meshIndices = {0u, 1u, 2u, 3u};
        outputExpression.deformationTypes = {dnac2::DeformationType::JointsOnly,
                                             dnac2::DeformationType::JointsAndBlendShapes,
                                             dnac2::DeformationType::JointsAndBlendShapes,
                                             dnac2::DeformationType::BlendShapesOnly};
        outputExpression.phases[phaseIndex].joints = {
            {{-2.0f, 0.0f, -1.0f},
             {dnac2::rad{dnac2::deg{-0.1f}}, dnac2::rad{dnac2::deg{-0.2f}}, dnac2::rad{dnac2::deg{-0.3f}}},
             {0.0f, 0.0f, 0.0f}},
            {{-1.0f, -1.0f, -1.0f},
             {dnac2::rad{dnac2::deg{-1.0f}}, dnac2::rad{dnac2::deg{-1.0f}}, dnac2::rad{dnac2::deg{-1.0f}}},
             {0.0f, 0.0f, 0.0f}}};
        outputExpression.phases[phaseIndex].lastCleanJoints = outputExpression.phases[phaseIndex].joints;

        outputExpression.phases[phaseIndex].sculpts.resize(4);
        outputExpression.phases[phaseIndex].sculpts[2] =
            dnac2::Mesh{{{1.0f, 1.0f, 1.0f}, {2.0f, 2.0f, 2.0f}, {3.0f, 3.0f, 3.0f}, {4.0f, 4.0f, 4.0f}}, &memRes};
        outputExpression.phases[phaseIndex].sculpts[3] =
            dnac2::Mesh{{{0.0f, 0.0f, 0.0f}, {2.0f, 2.0f, 2.0f}, {-1.0f, -1.0f, -1.0f}, {4.0f, 4.0f, 4.0f}}, &memRes};
        outputExpression.phases[phaseIndex].correctiveBlendShapes.resize(4);

        expectedExpression.phases.resize(phaseIndex + 1ul);
        expectedExpression.meshIndices = {0u, 1u, 2u, 3u};
        expectedExpression.deformationTypes = {dnac2::DeformationType::JointsOnly,
                                               dnac2::DeformationType::JointsAndBlendShapes,
                                               dnac2::DeformationType::JointsAndBlendShapes,
                                               dnac2::DeformationType::BlendShapesOnly};
        expectedExpression.phases[phaseIndex].joints = {
            {{-2.0f, 0.0f, -1.0f},
             {dnac2::rad{dnac2::deg{-0.1f}}, dnac2::rad{dnac2::deg{-0.2f}}, dnac2::rad{dnac2::deg{-0.3f}}},
             {0.0f, 0.0f, 0.0f}},
            {{-1.0f, -1.0f, -1.0f},
             {dnac2::rad{dnac2::deg{-1.0f}}, dnac2::rad{dnac2::deg{-1.0f}}, dnac2::rad{dnac2::deg{-1.0f}}},
             {0.0f, 0.0f, 0.0f}}};

        expectedExpression.phases[phaseIndex].correctiveBlendShapes.resize(4);
        dnac2::Vector<std::uint32_t> vertexIndices{0u, 1u, 2u, 3u};
        dnac2::Vector<tdm::fvec3> deltas{{-0.492449f, -2.476003f, -1.527140f},
                                         {0.999159f, -0.984738f, -0.009980f},
                                         {4.009910f, 2.043228f, 2.951215f},
                                         {8.008042f, 6.046557f, 6.949745f}};

        expectedExpression.phases[phaseIndex].correctiveBlendShapes[2] =
            dnac2::CorrectiveBlendShape{dnac2::ConstArrayView<std::uint32_t>{vertexIndices},
                                        dnac2::ConstArrayView<tdm::fvec3>{deltas},
                                        4u,
                                        &memRes};
        vertexIndices = {0u, 2u};
        deltas = {{-1.0f, -1.0f, -1.0f}, {-4.0f, -4.0f, -4.0f}};
        expectedExpression.phases[phaseIndex].correctiveBlendShapes[3] =
            dnac2::CorrectiveBlendShape{dnac2::ConstArrayView<std::uint32_t>{vertexIndices},
                                        dnac2::ConstArrayView<tdm::fvec3>{deltas},
                                        4u,
                                        &memRes};

        expectedExpression.phases[phaseIndex].sculpts.resize(4);
        expectedExpression.phases[phaseIndex].sculpts[2] =
            dnac2::Mesh{{{1.0f, 1.0f, 1.0f}, {2.0f, 2.0f, 2.0f}, {3.0f, 3.0f, 3.0f}, {4.0f, 4.0f, 4.0f}}, &memRes};

        expectedExpression.phases[phaseIndex].sculpts[3] =
            dnac2::Mesh{{{0.0f, 0.0f, 0.0f}, {2.0f, 2.0f, 2.0f}, {-1.0f, -1.0f, -1.0f}, {4.0f, 4.0f, 4.0f}}, &memRes};
    }

protected:
    dnac2::DefaultMemoryResource memRes;
    dnac2::ExpressionCalculationData expressionCalculationData{&memRes};
    dnac2::RawExpression expectedExpression{&memRes};
    dnac2::RawExpression outputExpression{&memRes};
};

}  // namespace

TEST_F(SculptToCBSExpressionFunctionTest, Calculate) {
    dnac2::SculptToCBSExpressionFunction sCBSExpressionFunction{&memRes};
    sCBSExpressionFunction.calculate(expressionCalculationData, {}, outputExpression);
    assertRawExpressionEQ(outputExpression, expectedExpression);
}

TEST_F(SculptToCBSExpressionFunctionTest, ChangedJointDeltasOldSculptRemains) {
    const std::uint16_t phaseIndex = 0;
    dnac2::SculptToCBSExpressionFunction sCBSExpressionFunction{&memRes};
    expectedExpression.phases[phaseIndex].joints = {
        {{-4.0f, 1.0f, 1.0f},
         {dnac2::rad{dnac2::deg{0.4f}}, dnac2::rad{dnac2::deg{0.0f}}, dnac2::rad{dnac2::deg{-0.3f}}},
         {0.0f, 0.0f, 0.0f}},
        {{-1.0f, 3.0f, 1.0f},
         {dnac2::rad{dnac2::deg{9.0f}}, dnac2::rad{dnac2::deg{5.0f}}, dnac2::rad{dnac2::deg{1.0f}}},
         {0.0f, 0.0f, 0.0f}}};
    outputExpression.phases[phaseIndex].joints = expectedExpression.phases[phaseIndex].joints;

    dnac2::Vector<std::uint32_t> vertexIndices{0u, 1u, 2u, 3u};
    // deltas for the old sculpt, and new joints
    dnac2::Vector<tdm::fvec3> deltas{{1.523210f, -5.547159f, -4.147501f},
                                     {2.994126f, -1.962741f, -2.007862f},
                                     {5.871234f, -2.821137f, -0.181912f},
                                     {9.790788f, 1.330486f, 3.728136f}};

    expectedExpression.phases[phaseIndex].correctiveBlendShapes[2] =
        dnac2::CorrectiveBlendShape{dnac2::ConstArrayView<std::uint32_t>{vertexIndices},
                                    dnac2::ConstArrayView<tdm::fvec3>{deltas},
                                    4u,
                                    &memRes};

    sCBSExpressionFunction.calculate(expressionCalculationData, {}, outputExpression);
    assertRawExpressionEQ(outputExpression, expectedExpression);
}

TEST_F(SculptToCBSExpressionFunctionTest, ChangedNeutralsOldSculptRemains) {
    const std::uint16_t phaseIndex = 0;
    // change neutral joints
    dnac2::Vector<dnac2::Joint> newNeutralJoints;
    newNeutralJoints.resize(
        2,
        dnac2::Joint{expressionCalculationData.rotationSequence, expressionCalculationData.rotationSigns, &memRes});
    newNeutralJoints[0].setTranslation(dnac2::fvec3{1.1f, -2.1f, 1.1f});
    newNeutralJoints[0].setRotation(
        dnac2::rad3{dnac2::rad{dnac2::deg{-3.2f}}, dnac2::rad{dnac2::deg{4.2f}}, dnac2::rad{dnac2::deg{5.2f}}});
    newNeutralJoints[1].setTranslation(dnac2::fvec3{0.0f, 7.1f, 3.0f});
    newNeutralJoints[1].setRotation(
        dnac2::rad3{dnac2::rad{dnac2::deg{90.0f}}, dnac2::rad{dnac2::deg{-78.2f}}, dnac2::rad{dnac2::deg{1.2f}}});
    expressionCalculationData.neutralJoints.push_back(
        {static_cast<std::uint16_t>(1), static_cast<std::uint32_t>(1), newNeutralJoints});

    // change neutral meshes
    dnac2::Vector<dnac2::Mesh> newNeutralMeshes;
    newNeutralMeshes.resize(4u);
    newNeutralMeshes[2] =
        dnac2::Mesh{{{5.0f, 5.0f, 5.0f}, {-3.0f, 4.0f, -4.0f}, {3.0f, 3.0f, 3.0f}, {7.0f, 5.0f, -6.0f}}, &memRes};
    newNeutralMeshes[3] =
        dnac2::Mesh{{{4.0f, 6.0f, 10.0f}, {-6.0f, 1.0f, 2.0f}, {2.0f, -1.0f, 1.0f}, {2.0f, -4.0f, 8.0f}}, &memRes};
    expressionCalculationData.neutralMeshes.push_back(
        {static_cast<std::uint16_t>(1), static_cast<std::uint32_t>(1), newNeutralMeshes});

    // change skin weights
    dnac2::Vector<dnac2::Matrix<dnac2::SkinWeightDeformer::Influence>> newSkinWeights;
    newSkinWeights.resize(4u);
    newSkinWeights[2] = {{{{0.25f, 0u}, {0.75f, 1u}}, {{0.7f, 0u}, {0.3f, 1u}}, {{1.0f, 0u}}, {{0.5f, 0u}, {0.5f, 1u}}}, &memRes};
    expressionCalculationData.skinWeights.push_back(
        {static_cast<std::uint16_t>(1), static_cast<std::uint32_t>(1), newSkinWeights});

    dnac2::SculptToCBSExpressionFunction sCBSExpressionFunction{&memRes};
    sCBSExpressionFunction.calculate(expressionCalculationData, {}, outputExpression);

    dnac2::Vector<std::uint32_t> vertexIndices{0u, 1u, 2u, 3u};
    // deltas for the old sculpt, old joints, but new neutral mesh, joints and skin weights
    dnac2::Vector<tdm::fvec3> deltas{{-6.094551f, -8.157291f, -1.921953f},
                                     {7.781547f, -1.966723f, 4.159942f},
                                     {1.110375f, 1.554443f, 0.462927f},
                                     {2.114464f, -4.044699f, 3.445845f}};

    expectedExpression.phases[phaseIndex].correctiveBlendShapes[2] =
        dnac2::CorrectiveBlendShape{dnac2::ConstArrayView<std::uint32_t>{vertexIndices},
                                    dnac2::ConstArrayView<tdm::fvec3>{deltas},
                                    4u,
                                    &memRes};

    // deltas for the old sculpt, old joints, but new neutral mesh, joints and skin weights
    deltas = {{-4.0f, -6.0f, -10.0f}, {8.0f, 1.0f, 0.0f}, {-3.0f, 0.0f, -2.0f}, {2.0f, 8.0f, -4.0f}};

    expectedExpression.phases[phaseIndex].correctiveBlendShapes[3] =
        dnac2::CorrectiveBlendShape{dnac2::ConstArrayView<std::uint32_t>{vertexIndices},
                                    dnac2::ConstArrayView<tdm::fvec3>{deltas},
                                    4u,
                                    &memRes};

    assertRawExpressionEQ(outputExpression, expectedExpression);
}

}  // namespace dnac2
