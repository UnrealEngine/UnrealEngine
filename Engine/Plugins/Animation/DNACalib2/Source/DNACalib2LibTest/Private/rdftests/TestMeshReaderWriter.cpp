// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "rdftests/TestRigDefinitionReaderWriter.h"

namespace {

template<typename TReaderWriterPair>
class MeshReaderWriterTest : public RigDefinitionReaderWriterTest<TReaderWriterPair> {};

}  // namespace

using TReaderWriterPairs =
    ::testing::Types<std::tuple<rdf::RigDefinitionBinaryStreamReaderImpl, rdf::RigDefinitionBinaryStreamWriterImpl>,
                     std::tuple<rdf::RigDefinitionJSONStreamReaderImpl, rdf::RigDefinitionJSONStreamWriterImpl>>;
TYPED_TEST_SUITE(MeshReaderWriterTest, TReaderWriterPairs, );

TYPED_TEST(MeshReaderWriterTest, MeshName) {
    const std::uint16_t index = 0U;
    const char* expected = "Mesh_1";
    this->writer->setMeshName(index, expected);
    this->writer->write();

    this->reader->read();
    auto actual = this->reader->getMeshName(index);
    ASSERT_STREQ(actual, expected);
    ASSERT_EQ(1U, this->reader->getMeshCount());
}

TYPED_TEST(MeshReaderWriterTest, MeshShaderIndex) {
    const std::uint16_t index = 0U;
    const std::uint16_t expected = 2U;
    this->writer->setMeshShaderIndex(index, expected);
    this->writer->write();

    this->reader->read();
    auto actual = this->reader->getMeshShaderIndex(index);
    ASSERT_EQ(actual, expected);
    ASSERT_EQ(1U, this->reader->getMeshCount());
}

TYPED_TEST(MeshReaderWriterTest, MeshExportedToRig) {
    const std::uint16_t index = 0U;
    const bool expected = true;
    this->writer->setMeshExportedToRig(index, expected);
    this->writer->write();

    this->reader->read();
    auto actual = this->reader->getMeshExportedToRig(index);
    ASSERT_EQ(actual, expected);
    ASSERT_EQ(1U, this->reader->getMeshCount());
}

TYPED_TEST(MeshReaderWriterTest, MeshVertexCount) {
    const std::uint16_t index = 0U;
    const std::uint32_t expected = 123U;
    this->writer->setMeshVertexCount(index, expected);
    this->writer->write();

    this->reader->read();
    auto actual = this->reader->getMeshVertexCount(index);
    ASSERT_EQ(actual, expected);
    ASSERT_EQ(1U, this->reader->getMeshCount());
}

TYPED_TEST(MeshReaderWriterTest, MeshUVCount) {
    const std::uint16_t index = 0U;
    const std::uint32_t expected = 124U;
    this->writer->setMeshUVCount(index, expected);
    this->writer->write();

    this->reader->read();
    auto actual = this->reader->getMeshUVCount(index);
    ASSERT_EQ(actual, expected);
    ASSERT_EQ(1U, this->reader->getMeshCount());
}

TYPED_TEST(MeshReaderWriterTest, MeshFaceCount) {
    const std::uint16_t index = 0U;
    const std::uint32_t expected = 126U;
    this->writer->setMeshFaceCount(index, expected);
    this->writer->write();

    this->reader->read();
    auto actual = this->reader->getMeshFaceCount(index);
    ASSERT_EQ(actual, expected);
    ASSERT_EQ(1U, this->reader->getMeshCount());
}

TYPED_TEST(MeshReaderWriterTest, MeshFaceVertexIndices) {
    const std::uint16_t meshIndex = 0U;
    const std::uint16_t faceIndex = 0U;
    const std::uint32_t expected[] = {4u, 5u, 8u, 9u};
    this->writer->setMeshFaceVertexIndices(meshIndex, faceIndex, expected, 4u);
    this->writer->write();

    this->reader->read();
    auto actual = this->reader->getMeshFaceVertexIndices(meshIndex, faceIndex);
    ASSERT_EQ(actual.size(), 4u);
    ASSERT_ELEMENTS_EQ(actual, expected, 4u);
    ASSERT_EQ(1U, this->reader->getMeshCount());
    ASSERT_EQ(1U, this->reader->getMeshFaceCount(meshIndex));
}

TYPED_TEST(MeshReaderWriterTest, MeshMaximumInfluencePerVertex) {
    const std::uint16_t index = 0U;
    const std::uint16_t expected = 12U;
    this->writer->setMeshMaximumInfluencePerVertex(index, expected);
    this->writer->write();

    this->reader->read();
    auto actual = this->reader->getMeshMaximumInfluencePerVertex(index);
    ASSERT_EQ(actual, expected);
    ASSERT_EQ(1U, this->reader->getMeshCount());
}

TYPED_TEST(MeshReaderWriterTest, MeshBlendShapeChannelCount) {
    const std::uint16_t index = 0U;
    const std::uint32_t expected = 120U;
    this->writer->setMeshBlendShapeChannelCount(index, expected);
    this->writer->write();

    this->reader->read();
    auto actual = this->reader->getMeshBlendShapeChannelCount(index);
    ASSERT_EQ(actual, expected);
    ASSERT_EQ(1U, this->reader->getMeshCount());
}

TYPED_TEST(MeshReaderWriterTest, ClearMeshNames) {
    this->writer->setMeshName(3U, "Mesh_4");
    this->writer->setMeshName(1U, "Mesh_2");
    this->writer->clearMeshes();
    this->writer->write();

    this->reader->read();
    ASSERT_EQ(0U, this->reader->getMeshCount());
}
