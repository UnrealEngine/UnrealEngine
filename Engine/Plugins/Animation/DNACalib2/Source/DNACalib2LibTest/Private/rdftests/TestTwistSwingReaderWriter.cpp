// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "rdftests/TestRigDefinitionReaderWriter.h"

namespace {

template<typename TReaderWriterPair>
class TwistSwingReaderWriterTest : public RigDefinitionReaderWriterTest<TReaderWriterPair> {};

}  // namespace

using TReaderWriterPairs =
    ::testing::Types<std::tuple<rdf::RigDefinitionBinaryStreamReaderImpl, rdf::RigDefinitionBinaryStreamWriterImpl>,
                     std::tuple<rdf::RigDefinitionJSONStreamReaderImpl, rdf::RigDefinitionJSONStreamWriterImpl>>;
TYPED_TEST_SUITE(TwistSwingReaderWriterTest, TReaderWriterPairs, );

TYPED_TEST(TwistSwingReaderWriterTest, TwistInputJointIndices) {
    const std::uint16_t index = 0U;
    const std::vector<std::uint16_t> expected{1U, 2U, 3U};
    this->writer->setTwistInputJointIndices(index, expected.data(), static_cast<std::uint16_t>(expected.size()));
    this->writer->write();

    this->reader->read();
    auto actual = this->reader->getTwistInputJointIndices(index);
    ASSERT_ELEMENTS_EQ(actual, expected, expected.size());
    ASSERT_EQ(1U, this->reader->getTwistCount());
}

TYPED_TEST(TwistSwingReaderWriterTest, TwistOutputJointIndices) {
    const std::uint16_t index = 0U;
    const std::vector<std::uint16_t> expected{2U, 3U, 4U};
    this->writer->setTwistOutputJointIndices(index, expected.data(), static_cast<std::uint16_t>(expected.size()));
    this->writer->write();

    this->reader->read();
    auto actual = this->reader->getTwistOutputJointIndices(index);
    ASSERT_ELEMENTS_EQ(actual, expected, expected.size());
    ASSERT_EQ(1U, this->reader->getTwistCount());
}

TYPED_TEST(TwistSwingReaderWriterTest, ClearTwists) {
    const std::vector<std::uint16_t> indices{2U, 3U, 4U};
    this->writer->setTwistOutputJointIndices(3U, indices.data(), static_cast<std::uint16_t>(indices.size()));
    this->writer->setTwistOutputJointIndices(1U, indices.data(), static_cast<std::uint16_t>(indices.size()));
    this->writer->clearTwists();
    this->writer->write();

    this->reader->read();
    ASSERT_EQ(0U, this->reader->getTwistCount());
}

TYPED_TEST(TwistSwingReaderWriterTest, SwingInputJointIndices) {
    const std::uint16_t index = 0U;
    const std::vector<std::uint16_t> expected{1U, 2U, 3U};
    this->writer->setSwingInputJointIndices(index, expected.data(), static_cast<std::uint16_t>(expected.size()));
    this->writer->write();

    this->reader->read();
    auto actual = this->reader->getSwingInputJointIndices(index);
    ASSERT_ELEMENTS_EQ(actual, expected, expected.size());
    ASSERT_EQ(1U, this->reader->getSwingCount());
}

TYPED_TEST(TwistSwingReaderWriterTest, SwingOutputJointIndices) {
    const std::uint16_t index = 0U;
    const std::vector<std::uint16_t> expected{2U, 3U, 4U};
    this->writer->setSwingOutputJointIndices(index, expected.data(), static_cast<std::uint16_t>(expected.size()));
    this->writer->write();

    this->reader->read();
    auto actual = this->reader->getSwingOutputJointIndices(index);
    ASSERT_ELEMENTS_EQ(actual, expected, expected.size());
    ASSERT_EQ(1U, this->reader->getSwingCount());
}

TYPED_TEST(TwistSwingReaderWriterTest, ClearSwings) {
    const std::vector<std::uint16_t> indices{2U, 3U, 4U};
    this->writer->setSwingOutputJointIndices(3U, indices.data(), static_cast<std::uint16_t>(indices.size()));
    this->writer->setSwingOutputJointIndices(1U, indices.data(), static_cast<std::uint16_t>(indices.size()));
    this->writer->clearSwings();
    this->writer->write();

    this->reader->read();
    ASSERT_EQ(0U, this->reader->getSwingCount());
}
