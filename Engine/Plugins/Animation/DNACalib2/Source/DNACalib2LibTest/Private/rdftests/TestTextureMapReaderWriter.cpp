// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "rdftests/TestRigDefinitionReaderWriter.h"

namespace {

template<typename TReaderWriterPair>
class TextureMapReaderWriterTest : public RigDefinitionReaderWriterTest<TReaderWriterPair> {};

}  // namespace

using TReaderWriterPairs =
    ::testing::Types<std::tuple<rdf::RigDefinitionBinaryStreamReaderImpl, rdf::RigDefinitionBinaryStreamWriterImpl>,
                     std::tuple<rdf::RigDefinitionJSONStreamReaderImpl, rdf::RigDefinitionJSONStreamWriterImpl>>;
TYPED_TEST_SUITE(TextureMapReaderWriterTest, TReaderWriterPairs, );

TYPED_TEST(TextureMapReaderWriterTest, TextureMapName) {
    const std::uint16_t index = 0U;
    const char* expected = "map_1";
    this->writer->setTextureMapName(index, expected);
    this->writer->write();

    this->reader->read();
    auto actual = this->reader->getTextureMapName(index);
    ASSERT_STREQ(actual, expected);
    ASSERT_EQ(1U, this->reader->getTextureMapCount());
}

TYPED_TEST(TextureMapReaderWriterTest, TextureMapTypeIndex) {
    const std::uint16_t index = 0U;
    const std::uint16_t expected = 2U;
    this->writer->setTextureMapTypeIndex(index, expected);
    this->writer->write();

    this->reader->read();
    auto actual = this->reader->getTextureMapTypeIndex(index);
    ASSERT_EQ(actual, expected);
    ASSERT_EQ(1U, this->reader->getTextureMapCount());
}

TYPED_TEST(TextureMapReaderWriterTest, TextureMapBase) {
    const std::uint16_t index = 0U;
    const bool expected = true;
    this->writer->setTextureMapBase(index, expected);
    this->writer->write();

    this->reader->read();
    auto actual = this->reader->getTextureMapBase(index);
    ASSERT_EQ(actual, expected);
    ASSERT_EQ(1U, this->reader->getTextureMapCount());
}

TYPED_TEST(TextureMapReaderWriterTest, ClearTextureMaps) {
    this->writer->setTextureMapName(3U, "map_4");
    this->writer->setTextureMapName(1U, "map_2");
    this->writer->clearTextureMaps();
    this->writer->write();

    this->reader->read();
    ASSERT_EQ(0U, this->reader->getTextureMapCount());
}
