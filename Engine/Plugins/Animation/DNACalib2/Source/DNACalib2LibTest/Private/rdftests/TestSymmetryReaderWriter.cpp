// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "rdftests/TestRigDefinitionReaderWriter.h"

namespace {

template<typename TReaderWriterPair>
class SymmetryReaderWriterTest : public RigDefinitionReaderWriterTest<TReaderWriterPair> {};

}  // namespace

using TReaderWriterPairs =
    ::testing::Types<std::tuple<rdf::RigDefinitionBinaryStreamReaderImpl, rdf::RigDefinitionBinaryStreamWriterImpl>,
                     std::tuple<rdf::RigDefinitionJSONStreamReaderImpl, rdf::RigDefinitionJSONStreamWriterImpl>>;
TYPED_TEST_SUITE(SymmetryReaderWriterTest, TReaderWriterPairs, );

TYPED_TEST(SymmetryReaderWriterTest, SymmetryJointMapping) {
    const std::vector<std::uint16_t> expected{1U, 0U, 0U};
    this->writer->setSymmetryJointMappings(expected.data(), static_cast<std::uint16_t>(expected.size()));
    this->writer->write();

    this->reader->read();
    auto actual = this->reader->getSymmetryJointMappings();
    ASSERT_ELEMENTS_EQ(actual, expected, expected.size());
}

TYPED_TEST(SymmetryReaderWriterTest, SymmetryJointSide) {
    const std::vector<rdf::SymmetrySide> expected{rdf::SymmetrySide::Left, rdf::SymmetrySide::Right, rdf::SymmetrySide::Center};
    this->writer->setSymmetryJointSides(expected.data(), static_cast<std::uint16_t>(expected.size()));
    this->writer->write();

    this->reader->read();
    auto actual = this->reader->getSymmetryJointSides();
    ASSERT_ELEMENTS_EQ(actual, expected, expected.size());
}

TYPED_TEST(SymmetryReaderWriterTest, SymmetryMeshMeshIndex) {
    const std::uint16_t index = 0U;
    const std::uint16_t expected = 2U;
    this->writer->setSymmetryMeshMeshIndex(index, expected);
    this->writer->write();

    this->reader->read();
    auto actual = this->reader->getSymmetryMeshMeshIndex(index);
    ASSERT_EQ(actual, expected);
    ASSERT_EQ(1U, this->reader->getSymmetryMeshCount());
}

TYPED_TEST(SymmetryReaderWriterTest, SymmetryMeshVertexMapping) {
    const std::uint16_t index = 0U;
    const std::vector<std::uint32_t> expected{1U, 0U, 0U};
    this->writer->setSymmetryMeshVertexMappings(index, expected.data(), static_cast<std::uint32_t>(expected.size()));
    this->writer->write();

    this->reader->read();
    auto actual = this->reader->getSymmetryMeshVertexMappings(index);
    ASSERT_ELEMENTS_EQ(actual, expected, expected.size());
    ASSERT_EQ(1U, this->reader->getSymmetryMeshCount());
}

TYPED_TEST(SymmetryReaderWriterTest, SymmetryMeshVertexMappingExceeding16Bit) {
    const std::uint16_t index = 0U;
    const std::uint32_t count = 96000U;
    std::vector<std::uint32_t> expected(count);
    for (std::uint32_t i = 0U; i < count; ++i) {
        expected[i] = count - 1U - i;
    }
    this->writer->setSymmetryMeshVertexMappings(index, expected.data(), count);
    this->writer->write();

    this->reader->read();
    auto actual = this->reader->getSymmetryMeshVertexMappings(index);
    ASSERT_EQ(static_cast<std::uint32_t>(actual.size()), count);
    ASSERT_ELEMENTS_EQ(actual, expected, expected.size());
    ASSERT_EQ(1U, this->reader->getSymmetryMeshCount());
}

TYPED_TEST(SymmetryReaderWriterTest, SymmetryMeshVertexSide) {
    const std::uint16_t index = 0U;
    const std::vector<rdf::SymmetrySide> expected{rdf::SymmetrySide::Left, rdf::SymmetrySide::Right, rdf::SymmetrySide::Center};
    this->writer->setSymmetryMeshVertexSides(index, expected.data(), static_cast<std::uint32_t>(expected.size()));
    this->writer->write();

    this->reader->read();
    auto actual = this->reader->getSymmetryMeshVertexSides(index);
    ASSERT_ELEMENTS_EQ(actual, expected, expected.size());
    ASSERT_EQ(1U, this->reader->getSymmetryMeshCount());
}

TYPED_TEST(SymmetryReaderWriterTest, SymmetryMeshVertexSideExceeding16Bit) {
    const std::uint16_t index = 0U;
    const std::uint32_t count = 96000U;
    std::vector<rdf::SymmetrySide> expected(count, rdf::SymmetrySide::Center);
    expected[70000U] = rdf::SymmetrySide::Left;
    std::vector<std::uint32_t> mapping(count);
    for (std::uint32_t i = 0U; i < count; ++i) {
        mapping[i] = i;
    }
    this->writer->setSymmetryMeshVertexMappings(index, mapping.data(), count);
    this->writer->setSymmetryMeshVertexSides(index, expected.data(), count);
    this->writer->write();

    this->reader->read();
    auto actual = this->reader->getSymmetryMeshVertexSides(index);
    ASSERT_EQ(static_cast<std::uint32_t>(actual.size()), count);
    ASSERT_ELEMENTS_EQ(actual, expected, expected.size());
    ASSERT_EQ(1U, this->reader->getSymmetryMeshCount());
}

TYPED_TEST(SymmetryReaderWriterTest, ClearSymmetryMeshes) {
    this->writer->setSymmetryMeshMeshIndex(3U, 0U);
    this->writer->setSymmetryMeshMeshIndex(1U, 1U);
    this->writer->clearSymmetryMeshes();
    this->writer->write();

    this->reader->read();
    ASSERT_EQ(0U, this->reader->getSymmetryMeshCount());
}
