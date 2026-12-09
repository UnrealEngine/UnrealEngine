// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "rdftests/TestRigDefinitionReaderWriter.h"
#include <iostream>

namespace {

template<typename TReaderWriterPair>
class ExpressionReaderWriterTest : public RigDefinitionReaderWriterTest<TReaderWriterPair> {};

}  // namespace

using TReaderWriterPairs =
    ::testing::Types<std::tuple<rdf::RigDefinitionBinaryStreamReaderImpl, rdf::RigDefinitionBinaryStreamWriterImpl>,
                     std::tuple<rdf::RigDefinitionJSONStreamReaderImpl, rdf::RigDefinitionJSONStreamWriterImpl>>;
TYPED_TEST_SUITE(ExpressionReaderWriterTest, TReaderWriterPairs, );

TYPED_TEST(ExpressionReaderWriterTest, ExpressionName) {
    const char* expected{"expression_1"};
    const std::uint16_t expressionIndex = 5U;
    this->writer->setExpressionName(expressionIndex, expected);
    this->writer->write();

    this->reader->read();
    auto actual = this->reader->getExpressionName(expressionIndex);
    ASSERT_STREQ(actual, expected);
    ASSERT_EQ(expressionIndex + 1U, this->reader->getExpressionCount());
}

TYPED_TEST(ExpressionReaderWriterTest, ExpressionType) {
    const rdf::ExpressionType expected{rdf::ExpressionType::Target};
    const std::uint16_t expressionIndex = 0U;
    this->writer->setExpressionType(expressionIndex, expected);
    this->writer->write();

    this->reader->read();
    auto actual = this->reader->getExpressionType(expressionIndex);
    ASSERT_EQ(actual, expected);
    ASSERT_EQ(expressionIndex + 1U, this->reader->getExpressionCount());
}

TYPED_TEST(ExpressionReaderWriterTest, ExpressionExportedToRig) {
    const std::uint16_t expressionIndex = 5U;
    this->writer->setExpressionExportedToRig(expressionIndex, true);
    this->writer->write();

    this->reader->read();
    ASSERT_EQ(this->reader->getExpressionExportedToRig(expressionIndex), true);
    ASSERT_EQ(this->reader->getExpressionExportedToRig(1000U), false);
    ASSERT_EQ(expressionIndex + 1U, this->reader->getExpressionCount());
}

TYPED_TEST(ExpressionReaderWriterTest, ExpressionPhaseCount) {
    const std::uint16_t expressionIndex = 5U;
    const std::uint16_t expected = 2U;
    this->writer->setExpressionPhaseCount(expressionIndex, expected);
    this->writer->write();

    this->reader->read();
    ASSERT_EQ(this->reader->getExpressionPhaseCount(expressionIndex), expected);
    ASSERT_EQ(this->reader->getExpressionPhaseCount(4), 0);
    ASSERT_EQ(expressionIndex + 1U, this->reader->getExpressionCount());
}

TYPED_TEST(ExpressionReaderWriterTest, ExpressionControlIndex) {
    const std::uint16_t expressionIndex = 5U;
    const std::uint16_t expected = 7U;
    this->writer->setExpressionControlIndex(expressionIndex, expected);
    this->writer->write();

    this->reader->read();
    ASSERT_EQ(this->reader->getExpressionControlIndex(expressionIndex), expected);
    ASSERT_EQ(expressionIndex + 1U, this->reader->getExpressionCount());
}

TYPED_TEST(ExpressionReaderWriterTest, ExpressionMeshIndices) {
    const std::uint16_t expressionIndex = 1U;
    const std::vector<std::uint16_t> expected{0U, 1U, 2U};
    this->writer->setExpressionMeshIndices(expressionIndex, expected.data(), static_cast<std::uint16_t>(expected.size()));
    this->writer->write();

    this->reader->read();
    auto actual = this->reader->getExpressionMeshIndices(expressionIndex);
    ASSERT_ELEMENTS_EQ(actual, expected, expected.size());
    ASSERT_EQ(expressionIndex + 1U, this->reader->getExpressionCount());
}

TYPED_TEST(ExpressionReaderWriterTest, ExpressionMeshDeformationTypes) {
    const std::uint16_t expressionIndex = 1U;
    const std::vector<rdf::DeformationType> expected{rdf::DeformationType::BlendShapesOnly,
                                                     rdf::DeformationType::JointsOnly,
                                                     rdf::DeformationType::BlendShapesOnly};
    this->writer->setExpressionMeshDeformationTypes(expressionIndex,
                                                    expected.data(),
                                                    static_cast<std::uint16_t>(expected.size()));
    this->writer->write();

    this->reader->read();
    auto actual = this->reader->getExpressionMeshDeformationTypes(expressionIndex);
    ASSERT_ELEMENTS_EQ(actual, expected, expected.size());
    ASSERT_EQ(expressionIndex + 1U, this->reader->getExpressionCount());
}

TYPED_TEST(ExpressionReaderWriterTest, ExpressionAnimatedMapIndices) {
    const std::uint16_t expressionIndex = 1U;
    const std::vector<std::uint16_t> expected{2U, 4U};
    this->writer->setExpressionAnimatedMapIndices(expressionIndex, expected.data(), static_cast<std::uint16_t>(expected.size()));
    this->writer->write();

    this->reader->read();
    auto actual = this->reader->getExpressionAnimatedMapIndices(expressionIndex);
    ASSERT_ELEMENTS_EQ(actual, expected, expected.size());
    ASSERT_EQ(expressionIndex + 1U, this->reader->getExpressionCount());
}

TYPED_TEST(ExpressionReaderWriterTest, ExpressionFunctionIndex) {
    const std::uint16_t expected{3U};
    const std::uint16_t expressionIndex = 0U;
    this->writer->setExpressionFunctionIndex(expressionIndex, expected);
    this->writer->write();

    this->reader->read();
    auto actual = this->reader->getExpressionFunctionIndex(expressionIndex);
    ASSERT_EQ(actual, expected);
    ASSERT_EQ(expressionIndex + 1U, this->reader->getExpressionCount());
}

TYPED_TEST(ExpressionReaderWriterTest, ExpressionFunctionType) {
    const rdf::ExpressionFunctionType expected{rdf::ExpressionFunctionType::Split};
    const std::uint16_t expressionIndex = 0U;
    this->writer->setExpressionFunctionType(expressionIndex, expected);
    this->writer->write();

    this->reader->read();
    auto actual = this->reader->getExpressionFunctionType(expressionIndex);
    ASSERT_EQ(actual, expected);
    ASSERT_EQ(expressionIndex + 1U, this->reader->getExpressionCount());
}

TYPED_TEST(ExpressionReaderWriterTest, ExpressionRegionIndices) {
    const std::uint16_t expressionIndex = 2U;
    const std::vector<std::uint16_t> expected{7U, 1U, 3U};
    this->writer->setExpressionRegionIndices(expressionIndex, expected.data(), static_cast<std::uint16_t>(expected.size()));
    this->writer->write();

    this->reader->read();
    auto actual = this->reader->getExpressionRegionIndices(expressionIndex);
    ASSERT_ELEMENTS_EQ(actual, expected, expected.size());
    ASSERT_EQ(expressionIndex + 1U, this->reader->getExpressionCount());
}

TYPED_TEST(ExpressionReaderWriterTest, JointsAffectedByExpression) {
    const std::vector<std::string> expressionNames = {"brow_down",
                                                      "brow_down_L",
                                                      "brow_down_R",
                                                      "brow_raiseIn",
                                                      "BraiseIn_Bdown__browInnerRaise_cmx",
                                                      "BraiseIn_Bdown__browInnerRaise_tgt",
                                                      "BraiseIn_Bdown__browInnerRaise_cor",
                                                      "BraiseIn_Bdown__browInnerRaise_L",
                                                      "BraiseIn_Bdown__browInnerRaise_R"};
    const std::vector<bool> expressionsExportedToRig = {false, true, true, true, false, false, false, true, false};
    const std::vector<rdf::ExpressionType> expressionTypes = {rdf::ExpressionType::Main,
                                                              rdf::ExpressionType::Split,
                                                              rdf::ExpressionType::Split,
                                                              rdf::ExpressionType::Main,
                                                              rdf::ExpressionType::Complex,
                                                              rdf::ExpressionType::Target,
                                                              rdf::ExpressionType::Corrective,
                                                              rdf::ExpressionType::Corrective,
                                                              rdf::ExpressionType::Corrective};
    const std::vector<rdf::ExpressionFunctionType> expressionFunctionTypes = {rdf::ExpressionFunctionType::NoOperation,
                                                                              rdf::ExpressionFunctionType::Split,
                                                                              rdf::ExpressionFunctionType::Split,
                                                                              rdf::ExpressionFunctionType::NoOperation,
                                                                              rdf::ExpressionFunctionType::Sum,
                                                                              rdf::ExpressionFunctionType::NoOperation,
                                                                              rdf::ExpressionFunctionType::Subtract,
                                                                              rdf::ExpressionFunctionType::Split,
                                                                              rdf::ExpressionFunctionType::Split};
    const std::vector<std::vector<std::uint16_t>> expressionRegions =
        {{0u, 1u, 2u}, {}, {}, {1u, 2u, 3u, 4u}, {}, {0u, 1u, 2u, 3u, 4u}, {}, {}, {}};

    const std::vector<std::uint16_t> splitJointsGroups = {0u, 0u, 1u, 1u, 1u, 2u, 2u, 2u, 3u};
    const std::vector<float> splitJointsMultipliers = {0.0f, 1.0f, 0.5f, 1.0f, 0.0f, 0.0f, 1.0f, 0.5f, 1.0f};
    const std::vector<std::vector<std::uint16_t>> splitJointIndices = {{1u, 2u, 5u}, {0u, 2u, 6u}, {0u, 3u, 7u}, {4u, 7u, 8u}};

    const std::vector<std::uint16_t> splitExpressionFunctionsSourceExpressionIndices = {0u, 0u, 6u, 6u};
    const std::vector<std::vector<std::uint16_t>> sumExpressionFunctionExpressionIndices = {{0u, 3u}};

    std::vector<std::string> regions = {"region_0", "region_1", "region_2", "region_3", "region_4", "region_5"};
    std::vector<std::vector<std::string>> jointsPerRegion;
    jointsPerRegion.resize(regions.size());
    jointsPerRegion[0] = {"joint_0", "joint_1", "joint_2", "joint_3"};
    jointsPerRegion[1] = {"joint_9", "joint_10"};
    jointsPerRegion[2] = {"joint_6", "joint_7", "joint_8"};
    jointsPerRegion[3] = {"joint_5"};
    jointsPerRegion[4] = {"joint_4", "joint_11"};
    jointsPerRegion[5] = {"joint_12", "joint_13", "joint_14"};

    std::vector<std::string> groups = {"group_0", "group_1", "group_2", "group_3"};
    std::vector<std::vector<std::string>> jointsPerGroup;
    jointsPerGroup.resize(groups.size());
    jointsPerGroup[0] = {"joint_0", "joint_2"};
    jointsPerGroup[1] = {"joint_1", "joint_3", "joint_9", "joint_10"};
    jointsPerGroup[2] = {"joint_4", "joint_5", "joint_6", "joint_7", "joint_8", "joint_11"};
    jointsPerGroup[3] = {"joint_12", "joint_13", "joint_14"};

    std::vector<std::string> joints = {"joint_0",
                                       "joint_1",
                                       "joint_2",
                                       "joint_3",
                                       "joint_4",
                                       "joint_5",
                                       "joint_6",
                                       "joint_7",
                                       "joint_8",
                                       "joint_9",
                                       "joint_10",
                                       "joint_11",
                                       "joint_12",
                                       "joint_13",
                                       "joint_14"};
    for (std::uint16_t i = 0; i < joints.size(); ++i) {
        this->writer->setJointName(i, joints[i].c_str());
    }

    const auto getJointIndex = [&joints](const char* name) {
        for (std::uint16_t i = 0; i < joints.size(); ++i) {
            if (joints[i] == name) {
                return i;
            }
        }
        return std::numeric_limits<std::uint16_t>::max();
    };

    std::vector<std::vector<std::string>> jointsPerLOD = {{"joint_0",
                                                           "joint_1",
                                                           "joint_2",
                                                           "joint_3",
                                                           "joint_4",
                                                           "joint_5",
                                                           "joint_6",
                                                           "joint_7",
                                                           "joint_8",
                                                           "joint_9",
                                                           "joint_10",
                                                           "joint_11",
                                                           "joint_12",
                                                           "joint_13",
                                                           "joint_14"}};

    std::vector<std::vector<std::uint16_t>> jointsIndicesPerLOD;
    jointsIndicesPerLOD.resize(jointsPerLOD.size());
    for (std::uint16_t i = 0; i < jointsPerLOD.size(); ++i) {
        jointsIndicesPerLOD[i].resize(jointsPerLOD[i].size());
        for (std::uint16_t j = 0; j < jointsPerLOD[i].size(); ++j) {
            jointsIndicesPerLOD[i][j] = getJointIndex(jointsPerLOD[i][j].c_str());
        }
    }

    for (std::uint16_t lod = 0; lod < jointsIndicesPerLOD.size(); ++lod) {
        this->writer->setLODJointIndices(lod,
                                         jointsIndicesPerLOD[lod].data(),
                                         static_cast<std::uint16_t>(jointsIndicesPerLOD[lod].size()));
    }

    std::vector<std::vector<std::uint16_t>> jointsIndicesPerRegion;
    jointsIndicesPerRegion.resize(jointsPerRegion.size());
    for (std::uint16_t i = 0; i < jointsPerRegion.size(); ++i) {
        jointsIndicesPerRegion[i].resize(jointsPerRegion[i].size());
        for (std::uint16_t j = 0; j < jointsPerRegion[i].size(); ++j) {
            jointsIndicesPerRegion[i][j] = getJointIndex(jointsPerRegion[i][j].c_str());
        }
    }

    for (std::uint16_t i = 0; i < regions.size(); ++i) {
        this->writer->setRegionName(i, regions[i].c_str());
        this->writer->setRegionJointIndices(i,
                                            jointsIndicesPerRegion[i].data(),
                                            static_cast<std::uint16_t>(jointsIndicesPerRegion[i].size()));
    }

    std::vector<std::vector<std::uint16_t>> jointsIndicesPerGroup;
    jointsIndicesPerGroup.resize(jointsPerGroup.size());
    for (std::uint16_t i = 0; i < jointsPerGroup.size(); ++i) {
        jointsIndicesPerGroup[i].resize(jointsPerGroup[i].size());
        for (std::uint16_t j = 0; j < jointsPerGroup[i].size(); ++j) {
            jointsIndicesPerGroup[i][j] = getJointIndex(jointsPerGroup[i][j].c_str());
        }
    }

    for (std::uint16_t i = 0; i < groups.size(); ++i) {
        this->writer->setJointGroupName(i, groups[i].c_str());
        this->writer->setJointGroupJointIndices(i,
                                                jointsIndicesPerGroup[i].data(),
                                                static_cast<std::uint16_t>(jointsIndicesPerGroup[i].size()));
    }

    for (std::uint16_t i = 0; i < expressionNames.size(); ++i) {
        this->writer->setExpressionName(i, expressionNames[i].c_str());
        this->writer->setExpressionExportedToRig(i, expressionsExportedToRig[i]);
        this->writer->setExpressionType(i, expressionTypes[i]);
        this->writer->setExpressionFunctionType(i, expressionFunctionTypes[i]);
        this->writer->setExpressionRegionIndices(i,
                                                 expressionRegions[i].data(),
                                                 static_cast<std::uint16_t>(expressionRegions[i].size()));
    }

    for (std::uint16_t i = 0; i < splitJointsGroups.size(); ++i) {
        this->writer->setSplitJointsJointGroupIndex(i, splitJointsGroups[i]);
        this->writer->setSplitJointsMultiplier(i, splitJointsMultipliers[i]);
    }

    for (std::uint16_t i = 0; i < splitExpressionFunctionsSourceExpressionIndices.size(); ++i) {
        this->writer->setSplitExpressionFunctionSourceExpressionIndex(i, splitExpressionFunctionsSourceExpressionIndices[i]);
        this->writer->setSplitExpressionFunctionSplitJointsIndices(i,
                                                                   splitJointIndices[i].data(),
                                                                   static_cast<std::uint16_t>(splitJointIndices[i].size()));
    }
    this->writer->setSumExpressionFunctionExpressionIndices(
        0,
        sumExpressionFunctionExpressionIndices[0].data(),
        static_cast<std::uint16_t>(sumExpressionFunctionExpressionIndices[0].size()));

    this->writer->setExpressionFunctionIndex(1u, 0u);
    this->writer->setExpressionFunctionIndex(2u, 1u);
    this->writer->setExpressionFunctionIndex(7u, 2u);
    this->writer->setExpressionFunctionIndex(8u, 3u);
    this->writer->setExpressionFunctionIndex(4u, 0u);

    this->writer->setPSDDefinitionComplexExpressionIndex(0u, 4u);
    this->writer->setPSDDefinitionTargetExpressionIndex(0u, 5u);
    this->writer->setPSDDefinitionCorrectiveExpressionIndex(0u, 6u);

    this->writer->setPSDNetPSDDefinitionIndex(0u, 0u);
    this->writer->setPSDNetOutputExpressionIndex(0u, 7u);
    this->writer->setPSDNetPSDDefinitionIndex(1u, 0u);
    this->writer->setPSDNetOutputExpressionIndex(1u, 8u);

    this->writer->write();

    this->reader->read();

    std::vector<std::string> expectedDNAJointGroupNames =
        {"region_00", "region_01", "region_40", "region_30", "region_20", "region_10", "region_50"};
    std::vector<std::vector<std::string>> expectedDNAJointGroupJointNames = {{"joint_0", "joint_2"},
                                                                             {"joint_1", "joint_3"},
                                                                             {"joint_4", "joint_11"},
                                                                             {"joint_5"},
                                                                             {"joint_6", "joint_7", "joint_8"},
                                                                             {"joint_9", "joint_10"},
                                                                             {"joint_12", "joint_13", "joint_14"}};

    ASSERT_EQ(expectedDNAJointGroupNames.size(), this->reader->getDNAJointGroupCount());
    ASSERT_EQ(expectedDNAJointGroupJointNames.size(), this->reader->getDNAJointGroupCount());

    for (std::uint16_t i = 0; i < this->reader->getDNAJointGroupCount(); ++i) {
        ASSERT_STREQ(expectedDNAJointGroupNames[i].c_str(), this->reader->getDNAJointGroupName(i).c_str());
        const auto indices = this->reader->getDNAJointGroupJointIndices(i);
        ASSERT_EQ(expectedDNAJointGroupJointNames[i].size(), indices.size());
        for (std::uint16_t j = 0; j < indices.size(); ++j) {
            ASSERT_STREQ(expectedDNAJointGroupJointNames[i][j].c_str(), this->reader->getJointName(indices[j]).c_str());
        }
    }

    const std::vector<std::vector<std::uint16_t>> expectedJointsAffectedByExpressions =
        // brow_down, dna joint groups: region_00, region_01, region_10, region_20
        {{0u, 1u, 2u, 3u, 6u, 7u, 8u, 9u, 10u},
         // brow_down_L, dna joint groups: region_00, region_01, region_10
         {0u, 1u, 2u, 3u, 9u, 10u},
         // brow_down_R, dna joint groups: region_01, region_10, region_20
         {1u, 3u, 6u, 7u, 8u, 9u, 10u},
         // brow_raiseIn, dna joint groups: region_10, region_20, region_30, region_40
         {4u, 5u, 6u, 7u, 8u, 9u, 10u, 11u},
         // BraiseIn_Bdown__browInnerRaise_cmx, dna joint groups: region_00, region_01, region_10, region_20, region_30, region_40
         {0u, 1u, 2u, 3u, 4u, 5u, 6u, 7u, 8u, 9u, 10u, 11u},
         // BraiseIn_Bdown__browInnerRaise_tgt, dna joint groups: region_00, region_01, region_10, region_20, region_30, region_40
         {0u, 1u, 2u, 3u, 4u, 5u, 6u, 7u, 8u, 9u, 10u, 11u},
         // BraiseIn_Bdown__browInnerRaise_cor, dna joint groups: region_00, region_01, region_10, region_20, region_30, region_40
         {0u, 1u, 2u, 3u, 4u, 5u, 6u, 7u, 8u, 9u, 10u, 11u},
         // BraiseIn_Bdown__browInnerRaise_L, dna joint groups: region_01, region_10, region_20, region_30, region_40
         {1u, 3u, 4u, 5u, 6u, 7u, 8u, 9u, 10u, 11u},
         // BraiseIn_Bdown__browInnerRaise_R, dna joint groups: region_20, region_30, region_40
         {4u, 5u, 6u, 7u, 8u, 11u}};

    for (std::uint16_t exprIndex = 0; exprIndex < expressionNames.size(); ++exprIndex) {
        auto actual = this->reader->getJointIndicesAffectedByExpression(exprIndex);
        ASSERT_EQ(actual.size(), expectedJointsAffectedByExpressions[exprIndex].size());
        ASSERT_ELEMENTS_EQ(actual,
                           expectedJointsAffectedByExpressions[exprIndex],
                           expectedJointsAffectedByExpressions[exprIndex].size());
    }
}

TYPED_TEST(ExpressionReaderWriterTest, SumFunctionExpressionIndicesWithCorrectives) {
    const std::vector<std::string> expressionNames = {"brow_down",
                                                      "brow_down_L",
                                                      "brow_down_R",
                                                      "brow_raiseIn",
                                                      "BraiseIn_Bdown__browInnerRaise_cmx",
                                                      "BraiseIn_Bdown__browInnerRaise_tgt",
                                                      "BraiseIn_Bdown__browInnerRaise_cor",
                                                      "BraiseIn_Bdown__browInnerRaise_L",
                                                      "BraiseIn_Bdown__browInnerRaise_R",
                                                      "brow_lateral",
                                                      "BraiseIn_Bdown_Blateral_cmx",
                                                      "BraiseIn_Bdown_Blateral_tgt",
                                                      "BraiseIn_Bdown_Blateral_cor"};
    const std::vector<bool> expressionsExportedToRig =
        {false, true, true, true, false, false, false, true, false, true, false, false, true};
    const std::vector<rdf::ExpressionType> expressionTypes = {rdf::ExpressionType::Main,
                                                              rdf::ExpressionType::Split,
                                                              rdf::ExpressionType::Split,
                                                              rdf::ExpressionType::Main,
                                                              rdf::ExpressionType::Complex,
                                                              rdf::ExpressionType::Target,
                                                              rdf::ExpressionType::Corrective,
                                                              rdf::ExpressionType::Corrective,
                                                              rdf::ExpressionType::Corrective,
                                                              rdf::ExpressionType::Main,
                                                              rdf::ExpressionType::Complex,
                                                              rdf::ExpressionType::Target,
                                                              rdf::ExpressionType::Corrective};
    const std::vector<rdf::ExpressionFunctionType> expressionFunctionTypes = {rdf::ExpressionFunctionType::NoOperation,
                                                                              rdf::ExpressionFunctionType::Split,
                                                                              rdf::ExpressionFunctionType::Split,
                                                                              rdf::ExpressionFunctionType::NoOperation,
                                                                              rdf::ExpressionFunctionType::Sum,
                                                                              rdf::ExpressionFunctionType::NoOperation,
                                                                              rdf::ExpressionFunctionType::Subtract,
                                                                              rdf::ExpressionFunctionType::Split,
                                                                              rdf::ExpressionFunctionType::Split,
                                                                              rdf::ExpressionFunctionType::NoOperation,
                                                                              rdf::ExpressionFunctionType::Sum,
                                                                              rdf::ExpressionFunctionType::NoOperation,
                                                                              rdf::ExpressionFunctionType::Subtract};

    const std::vector<std::vector<std::uint16_t>> sumExpressionFunctionExpressionIndices = {{0u, 3u}, {0u, 3u, 9u}};
    const std::vector<std::vector<float>> sumExpressionFunctionMultipliers = {{1.0f, 0.8f}, {0.25f, 1.0f, 1.0f}};

    for (std::uint16_t i = 0; i < expressionNames.size(); ++i) {
        this->writer->setExpressionName(i, expressionNames[i].c_str());
        this->writer->setExpressionExportedToRig(i, expressionsExportedToRig[i]);
        this->writer->setExpressionType(i, expressionTypes[i]);
        this->writer->setExpressionFunctionType(i, expressionFunctionTypes[i]);
    }

    for (std::uint16_t i = 0; i < sumExpressionFunctionExpressionIndices.size(); ++i) {
        this->writer->setSumExpressionFunctionExpressionIndices(
            i,
            sumExpressionFunctionExpressionIndices[i].data(),
            static_cast<std::uint16_t>(sumExpressionFunctionExpressionIndices[i].size()));
        this->writer->setSumExpressionFunctionMultipliers(i,
                                                          sumExpressionFunctionMultipliers[i].data(),
                                                          static_cast<std::uint16_t>(sumExpressionFunctionMultipliers[i].size()));
    }

    this->writer->setExpressionFunctionIndex(4u, 0u);
    this->writer->setExpressionFunctionIndex(10u, 1u);

    this->writer->setPSDDefinitionComplexExpressionIndex(0u, 4u);
    this->writer->setPSDDefinitionTargetExpressionIndex(0u, 5u);
    this->writer->setPSDDefinitionCorrectiveExpressionIndex(0u, 6u);

    this->writer->setPSDDefinitionComplexExpressionIndex(1u, 10u);
    this->writer->setPSDDefinitionTargetExpressionIndex(1u, 11u);
    this->writer->setPSDDefinitionCorrectiveExpressionIndex(1u, 12u);

    this->writer->write();

    this->reader->read();

    std::vector<std::vector<std::uint16_t>> expectedSumExpressionIndices = {{0u, 3u}, {0u, 3u, 9u}};
    std::vector<std::vector<std::uint16_t>> expectedSumExpressionIndicesWithCorrectives = {{0u, 3u}, {0u, 3u, 9u, 6u}};

    for (std::uint16_t fi = 0; fi < this->reader->getSumExpressionFunctionCount(); ++fi) {
        const auto& sumFunctionExpressionIndices = this->reader->getSumExpressionFunctionExpressionIndices(fi);
        const auto& sumFunctionExpressionIndicesWithCorrectives =
            this->reader->getSumExpressionFunctionExpressionIndicesWithCorrectives(fi);
        ASSERT_ELEMENTS_EQ(expectedSumExpressionIndices[fi],
                           sumFunctionExpressionIndices,
                           expectedSumExpressionIndices[fi].size());
        ASSERT_ELEMENTS_EQ(expectedSumExpressionIndicesWithCorrectives[fi],
                           sumFunctionExpressionIndicesWithCorrectives,
                           expectedSumExpressionIndicesWithCorrectives[fi].size());
    }
}

TYPED_TEST(ExpressionReaderWriterTest, Expression) {
    const std::uint16_t index1 = 0U;
    const std::uint16_t index2 = 4U;

    const char* name = "expression_0";
    const std::uint16_t rawControlIndex = 19U;
    const rdf::ExpressionType expressionType1 = rdf::ExpressionType::Main;
    const rdf::ExpressionType expressionType2 = rdf::ExpressionType::Complex;
    const std::uint16_t function = 42U;
    const rdf::ExpressionFunctionType functionType = rdf::ExpressionFunctionType::Split;
    const std::vector<std::uint16_t> meshes{3U, 8U, 5U, 2U};
    const std::vector<rdf::DeformationType> deformationTypes{rdf::DeformationType::BlendShapesOnly,
                                                             rdf::DeformationType::BlendShapesOnly,
                                                             rdf::DeformationType::JointsAndBlendShapes};
    const bool isExported = true;
    this->writer->setExpressionName(index1, name);
    this->writer->setExpressionType(index1, expressionType1);
    this->writer->setExpressionExportedToRig(index1, isExported);
    this->writer->setExpressionControlIndex(index1, rawControlIndex);
    this->writer->setExpressionMeshIndices(index1, meshes.data(), static_cast<std::uint16_t>(meshes.size()));
    this->writer->setExpressionMeshDeformationTypes(index1,
                                                    deformationTypes.data(),
                                                    static_cast<std::uint16_t>(deformationTypes.size()));
    this->writer->setExpressionFunctionIndex(index1, function);
    this->writer->setExpressionFunctionType(index1, functionType);

    this->writer->setExpressionFunctionIndex(index2, function);
    this->writer->setExpressionType(index2, expressionType2);
    this->writer->setExpressionMeshIndices(index2, meshes.data() + 1, static_cast<std::uint16_t>(meshes.size() - 1U));

    this->writer->write();

    this->reader->read();

    ASSERT_STREQ(this->reader->getExpressionName(index1), name);
    ASSERT_EQ(this->reader->getExpressionControlIndex(index1), rawControlIndex);
    ASSERT_EQ(this->reader->getExpressionType(index1), expressionType1);
    ASSERT_EQ(this->reader->getExpressionFunctionIndex(index1), function);
    ASSERT_EQ(this->reader->getExpressionFunctionType(index1), functionType);
    ASSERT_EQ(this->reader->getExpressionExportedToRig(index1), isExported);
    ASSERT_ELEMENTS_EQ(this->reader->getExpressionMeshIndices(index1), meshes, meshes.size());
    ASSERT_ELEMENTS_EQ(this->reader->getExpressionMeshDeformationTypes(index1), deformationTypes, deformationTypes.size());

    ASSERT_EQ(this->reader->getExpressionType(index2), expressionType2);
    ASSERT_EQ(this->reader->getExpressionFunctionIndex(index2), function);
    ASSERT_EQ(this->reader->getExpressionFunctionType(index2), rdf::ExpressionFunctionType::Unspecified);
    ASSERT_EQ(this->reader->getExpressionExportedToRig(index2), false);
    ASSERT_ELEMENTS_EQ(this->reader->getExpressionMeshIndices(index2),
                       std::vector<std::uint16_t>(meshes.cbegin() + 1, meshes.cend()),
                       meshes.size() - 1U);

    ASSERT_EQ(5U, this->reader->getExpressionCount());
}

TYPED_TEST(ExpressionReaderWriterTest, ClearExpressions) {
    this->writer->setExpressionType(0U, rdf::ExpressionType::Corrective);
    this->writer->setExpressionName(6U, "expression_1");
    this->writer->clearExpressions();
    this->writer->write();

    this->reader->read();
    ASSERT_EQ(0U, this->reader->getExpressionCount());
}
