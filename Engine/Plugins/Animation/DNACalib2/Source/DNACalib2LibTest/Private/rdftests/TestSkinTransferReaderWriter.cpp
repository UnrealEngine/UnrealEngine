// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "rdftests/TestRigDefinitionReaderWriter.h"

namespace {

template<typename TReaderWriterPair>
class SkinTransferReaderWriterTest : public RigDefinitionReaderWriterTest<TReaderWriterPair> {};

}  // namespace

using TReaderWriterPairs =
    ::testing::Types<std::tuple<rdf::RigDefinitionBinaryStreamReaderImpl, rdf::RigDefinitionBinaryStreamWriterImpl>,
                     std::tuple<rdf::RigDefinitionJSONStreamReaderImpl, rdf::RigDefinitionJSONStreamWriterImpl>>;
TYPED_TEST_SUITE(SkinTransferReaderWriterTest, TReaderWriterPairs, );

TYPED_TEST(SkinTransferReaderWriterTest, SkinTransferGeometryMeshIndex) {
    const std::uint16_t index = 0U;
    const std::uint16_t expected = 2U;
    this->writer->setSkinTransferGeometryMeshIndex(index, expected);
    this->writer->write();

    this->reader->read();
    auto actual = this->reader->getSkinTransferGeometryMeshIndex(index);
    ASSERT_EQ(actual, expected);
    ASSERT_EQ(1U, this->reader->getSkinTransferCount());
}

TYPED_TEST(SkinTransferReaderWriterTest, SkinTransferTargetMeshIndex) {
    const std::uint16_t index = 0U;
    const std::uint16_t expected = 3U;
    this->writer->setSkinTransferTargetMeshIndex(index, expected);
    this->writer->write();

    this->reader->read();
    auto actual = this->reader->getSkinTransferTargetMeshIndex(index);
    ASSERT_EQ(actual, expected);
    ASSERT_EQ(1U, this->reader->getSkinTransferCount());
}

TYPED_TEST(SkinTransferReaderWriterTest, SkinTransferSourceMeshIndex) {
    const std::uint16_t index = 0U;
    const std::uint16_t expected = 4U;
    this->writer->setSkinTransferSourceMeshIndex(index, expected);
    this->writer->write();

    this->reader->read();
    auto actual = this->reader->getSkinTransferSourceMeshIndex(index);
    ASSERT_EQ(actual, expected);
    ASSERT_EQ(1U, this->reader->getSkinTransferCount());
}

TYPED_TEST(SkinTransferReaderWriterTest, SkinTransferTargetJointIndex) {
    const std::uint16_t index = 0U;
    const std::uint16_t mappingIndex = 0U;
    const std::uint16_t expected = 7U;
    this->writer->setSkinTransferTargetJointIndex(index, mappingIndex, expected);
    this->writer->write();

    this->reader->read();
    auto actual = this->reader->getSkinTransferTargetJointIndex(index, mappingIndex);
    ASSERT_EQ(actual, expected);
    ASSERT_EQ(1U, this->reader->getSkinTransferCount());
    ASSERT_EQ(1U, this->reader->getSkinTransferMappingCount(index));
}

TYPED_TEST(SkinTransferReaderWriterTest, SkinTransferSourceJointIndices) {
    const std::uint16_t index = 0U;
    const std::uint16_t mappingIndex = 0U;
    const std::vector<std::uint16_t> expected{8U, 9U};
    this->writer->setSkinTransferSourceJointIndices(index,
                                                    mappingIndex,
                                                    expected.data(),
                                                    static_cast<std::uint16_t>(expected.size()));
    this->writer->write();

    this->reader->read();
    auto actual = this->reader->getSkinTransferSourceJointIndices(index, mappingIndex);
    ASSERT_ELEMENTS_EQ(actual, expected, expected.size());
    ASSERT_EQ(1U, this->reader->getSkinTransferCount());
    ASSERT_EQ(1U, this->reader->getSkinTransferMappingCount(index));
}

TYPED_TEST(SkinTransferReaderWriterTest, ClearSkinTransfers) {
    const std::uint16_t index = 0U;
    const std::uint16_t expected = 2U;
    this->writer->setSkinTransferGeometryMeshIndex(index, expected);
    this->writer->clearSkinTransfers();
    this->writer->write();

    this->reader->read();
    ASSERT_EQ(0U, this->reader->getSkinTransferCount());
}

TYPED_TEST(SkinTransferReaderWriterTest, ClearSkinTransferMappings) {
    const std::uint16_t index = 0U;
    const std::uint16_t mappingIndex = 0U;
    const std::uint16_t expected = 7U;
    this->writer->setSkinTransferTargetJointIndex(index, mappingIndex, expected);
    this->writer->clearSkinTransferMappings(index);
    this->writer->write();

    this->reader->read();
    ASSERT_EQ(1U, this->reader->getSkinTransferCount());
    ASSERT_EQ(0U, this->reader->getSkinTransferMappingCount(index));
}
