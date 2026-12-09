// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "rdftests/TestRigDefinitionReaderWriter.h"

namespace {

template<typename TReaderWriterPair>
class JointReaderWriterTest : public RigDefinitionReaderWriterTest<TReaderWriterPair> {};

}  // namespace

using TReaderWriterPairs =
    ::testing::Types<std::tuple<rdf::RigDefinitionBinaryStreamReaderImpl, rdf::RigDefinitionBinaryStreamWriterImpl>,
                     std::tuple<rdf::RigDefinitionJSONStreamReaderImpl, rdf::RigDefinitionJSONStreamWriterImpl>>;
TYPED_TEST_SUITE(JointReaderWriterTest, TReaderWriterPairs, );

TYPED_TEST(JointReaderWriterTest, JointName) {
    const std::uint16_t index = 0U;
    const char* expected = "joint_1";
    this->writer->setJointName(index, expected);
    this->writer->write();

    this->reader->read();
    auto actual = this->reader->getJointName(index);
    ASSERT_STREQ(actual, expected);
    ASSERT_EQ(1U, this->reader->getJointCount());
}

TYPED_TEST(JointReaderWriterTest, JointColor) {
    const std::uint16_t index = 0U;
    const rdf::Vector3 expected = {0.5f, 0.25f, 0.0f};
    this->writer->setJointColor(index, expected);
    this->writer->write();

    this->reader->read();
    auto actual = this->reader->getJointColor(index);
    ASSERT_EQ(actual, expected);
    ASSERT_EQ(1U, this->reader->getJointCount());
}

TYPED_TEST(JointReaderWriterTest, JointRadius) {
    const std::uint16_t index = 0U;
    const float expected = 0.5f;
    this->writer->setJointRadius(index, expected);
    this->writer->write();

    this->reader->read();
    auto actual = this->reader->getJointRadius(index);
    ASSERT_EQ(actual, expected);
    ASSERT_EQ(1U, this->reader->getJointCount());
}

TYPED_TEST(JointReaderWriterTest, JointHierarchy) {
    const std::vector<std::uint16_t> expected{1U, 2U, 3U, 4U, 5U, 6U, 7U};
    this->writer->setJointHierarchy(expected.data(), static_cast<std::uint16_t>(expected.size()));
    this->writer->write();

    this->reader->read();
    auto actual = this->reader->getJointHierarchy();
    ASSERT_EQ(actual.size(), expected.size());
    ASSERT_ELEMENTS_EQ(actual, expected, expected.size());
}

TYPED_TEST(JointReaderWriterTest, ClearJoints) {
    this->writer->setJointName(3U, "joint_4");
    this->writer->setJointName(1U, "joint_2");
    this->writer->clearJoints();
    this->writer->write();

    this->reader->read();
    ASSERT_EQ(0U, this->reader->getJointCount());
}
