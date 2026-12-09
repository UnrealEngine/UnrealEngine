// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "rdftests/TestRigDefinitionReaderWriter.h"

namespace {

template<typename TReaderWriterPair>
class SplitJointsReaderWriterTest : public RigDefinitionReaderWriterTest<TReaderWriterPair> {};

}  // namespace

using TReaderWriterPairs =
    ::testing::Types<std::tuple<rdf::RigDefinitionBinaryStreamReaderImpl, rdf::RigDefinitionBinaryStreamWriterImpl>,
                     std::tuple<rdf::RigDefinitionJSONStreamReaderImpl, rdf::RigDefinitionJSONStreamWriterImpl>>;
TYPED_TEST_SUITE(SplitJointsReaderWriterTest, TReaderWriterPairs, );

TYPED_TEST(SplitJointsReaderWriterTest, SplitJointsJointGroup) {
    const std::uint16_t index = 0U;
    const std::uint16_t expected = 5U;
    this->writer->setSplitJointsJointGroupIndex(index, expected);
    this->writer->write();

    this->reader->read();
    auto actual = this->reader->getSplitJointsJointGroupIndex(index);
    ASSERT_EQ(actual, expected);
    ASSERT_EQ(1U, this->reader->getSplitJointsCount());
}

TYPED_TEST(SplitJointsReaderWriterTest, SplitJointsMultiplier) {
    const std::uint16_t index = 0U;
    const float expected = 5.0f;
    this->writer->setSplitJointsMultiplier(index, expected);
    this->writer->write();

    this->reader->read();
    auto actual = this->reader->getSplitJointsMultiplier(index);
    ASSERT_EQ(actual, expected);
    ASSERT_EQ(1U, this->reader->getSplitJointsCount());
}

TYPED_TEST(SplitJointsReaderWriterTest, SplitJointsRotation) {
    const std::uint16_t index = 0U;
    const rdf::Vector3 expected{7.0f, 6.0f, 3.4f};
    this->writer->setSplitJointsRotation(index, expected);
    this->writer->write();

    this->reader->read();
    auto actual = this->reader->getSplitJointsRotation(index);
    ASSERT_EQ(actual, expected);
    ASSERT_EQ(1U, this->reader->getSplitJointsCount());
}

TYPED_TEST(SplitJointsReaderWriterTest, ClearSplitJoints) {
    this->writer->setSplitJointsJointGroupIndex(4U, 6U);
    this->writer->clearSplitJoints();
    this->writer->write();

    this->reader->read();
    ASSERT_EQ(0U, this->reader->getSplitJointsCount());
}
