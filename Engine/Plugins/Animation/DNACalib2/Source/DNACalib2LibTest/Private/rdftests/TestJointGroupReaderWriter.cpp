// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "rdftests/TestRigDefinitionReaderWriter.h"
#include <cstdint>

namespace {

template<typename TReaderWriterPair>
class JointGroupReaderWriterTest : public RigDefinitionReaderWriterTest<TReaderWriterPair> {};

}  // namespace

using TReaderWriterPairs =
    ::testing::Types<std::tuple<rdf::RigDefinitionBinaryStreamReaderImpl, rdf::RigDefinitionBinaryStreamWriterImpl>,
                     std::tuple<rdf::RigDefinitionJSONStreamReaderImpl, rdf::RigDefinitionJSONStreamWriterImpl>>;
TYPED_TEST_SUITE(JointGroupReaderWriterTest, TReaderWriterPairs, );

TYPED_TEST(JointGroupReaderWriterTest, JointGroupName) {
    const std::uint16_t index = 0U;
    const char* expected = "joint_group_1";
    this->writer->setJointGroupName(index, expected);
    this->writer->write();

    this->reader->read();
    auto actual = this->reader->getJointGroupName(index);
    ASSERT_STREQ(actual, expected);
    ASSERT_EQ(1U, this->reader->getJointGroupCount());
}

TYPED_TEST(JointGroupReaderWriterTest, JointGroupJoints) {
    const std::uint16_t index = 0U;
    const std::vector<std::uint16_t> expected{1U, 2U, 3U, 4U, 5U, 6U, 7U};
    this->writer->setJointGroupJointIndices(index, expected.data(), static_cast<std::uint16_t>(expected.size()));
    this->writer->write();

    this->reader->read();
    auto actual = this->reader->getJointGroupJointIndices(index);
    ASSERT_ELEMENTS_EQ(actual, expected, expected.size());
    ASSERT_EQ(1U, this->reader->getJointGroupCount());
}

TYPED_TEST(JointGroupReaderWriterTest, ClearJointGroups) {
    this->writer->setJointGroupName(3U, "joint_group_4");
    this->writer->setJointGroupName(1U, "joint_group_2");
    this->writer->clearJointGroups();
    this->writer->write();

    this->reader->read();
    ASSERT_EQ(0U, this->reader->getJointGroupCount());
}

TYPED_TEST(JointGroupReaderWriterTest, DNAJointGroups) {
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

    for (std::uint16_t i = 0; i < this->reader->getDNAJointGroupCount(); ++i) {
        ASSERT_STREQ(expectedDNAJointGroupNames[i].c_str(), this->reader->getDNAJointGroupName(i).c_str());
        const auto indices = this->reader->getDNAJointGroupJointIndices(i);
        for (std::uint16_t j = 0; j < indices.size(); ++j) {
            ASSERT_STREQ(expectedDNAJointGroupJointNames[i][j].c_str(), this->reader->getJointName(indices[j]).c_str());
        }
    }
}
