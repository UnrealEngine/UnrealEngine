// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "rdftests/TestRigDefinitionReaderWriter.h"

namespace {

template<typename TReaderWriterPair>
class LODReaderWriterTest : public RigDefinitionReaderWriterTest<TReaderWriterPair> {};

}  // namespace

using TReaderWriterPairs =
    ::testing::Types<std::tuple<rdf::RigDefinitionBinaryStreamReaderImpl, rdf::RigDefinitionBinaryStreamWriterImpl>,
                     std::tuple<rdf::RigDefinitionJSONStreamReaderImpl, rdf::RigDefinitionJSONStreamWriterImpl>>;
TYPED_TEST_SUITE(LODReaderWriterTest, TReaderWriterPairs, );

TYPED_TEST(LODReaderWriterTest, LODPSDNetIndices) {
    const std::uint16_t index = 0U;
    const std::vector<std::uint16_t> expected{1U, 2U, 3U, 4U, 5U, 6U, 7U};
    this->writer->setLODPSDNetIndices(index, expected.data(), static_cast<std::uint16_t>(expected.size()));
    this->writer->write();

    this->reader->read();
    auto actual = this->reader->getLODPSDNetIndices(index);
    ASSERT_ELEMENTS_EQ(actual, expected, expected.size());
    ASSERT_EQ(1U, this->reader->getLODCount());
}

TYPED_TEST(LODReaderWriterTest, LODJointIndices) {
    const std::uint16_t index = 0U;
    const std::vector<std::uint16_t> expected{1U, 2U, 3U, 4U, 5U, 6U, 7U};
    this->writer->setLODJointIndices(index, expected.data(), static_cast<std::uint16_t>(expected.size()));
    this->writer->write();

    this->reader->read();
    auto actual = this->reader->getLODJointIndices(index);
    ASSERT_ELEMENTS_EQ(actual, expected, expected.size());
    ASSERT_EQ(1U, this->reader->getLODCount());
}

TYPED_TEST(LODReaderWriterTest, LODBlendShapeChannelIndices) {
    const std::uint16_t index = 0U;
    const std::vector<std::uint16_t> expected{1U, 2U, 3U, 4U, 5U, 6U, 7U};
    this->writer->setLODBlendShapeChannelIndices(index, expected.data(), static_cast<std::uint16_t>(expected.size()));
    this->writer->write();

    this->reader->read();
    auto actual = this->reader->getLODBlendShapeChannelIndices(index);
    ASSERT_ELEMENTS_EQ(actual, expected, expected.size());
    ASSERT_EQ(1U, this->reader->getLODCount());
}

TYPED_TEST(LODReaderWriterTest, LODAnimatedMapChannelIndices) {
    const std::uint16_t index = 0U;
    const std::vector<std::uint16_t> expected{1U, 2U, 3U, 4U, 5U, 6U, 7U};
    this->writer->setLODAnimatedMapChannelIndices(index, expected.data(), static_cast<std::uint16_t>(expected.size()));
    this->writer->write();

    this->reader->read();
    auto actual = this->reader->getLODAnimatedMapChannelIndices(index);
    ASSERT_ELEMENTS_EQ(actual, expected, expected.size());
    ASSERT_EQ(1U, this->reader->getLODCount());
}

TYPED_TEST(LODReaderWriterTest, LODMeshIndices) {
    const std::uint16_t index = 0U;
    const std::vector<std::uint16_t> expected{1U, 2U, 3U, 4U, 5U, 6U, 7U};
    this->writer->setLODMeshIndices(index, expected.data(), static_cast<std::uint16_t>(expected.size()));
    this->writer->write();

    this->reader->read();
    auto actual = this->reader->getLODMeshIndices(index);
    ASSERT_ELEMENTS_EQ(actual, expected, expected.size());
    ASSERT_EQ(1U, this->reader->getLODCount());
}

TYPED_TEST(LODReaderWriterTest, ClearLODs) {
    const std::vector<std::uint16_t> indices{1U, 2U, 3U, 4U};
    this->writer->setLODPSDNetIndices(3U, indices.data(), static_cast<std::uint16_t>(indices.size()));
    this->writer->setLODPSDNetIndices(1U, indices.data(), static_cast<std::uint16_t>(indices.size()));
    this->writer->clearLODs();
    this->writer->write();

    this->reader->read();
    ASSERT_EQ(0U, this->reader->getLODCount());
}
