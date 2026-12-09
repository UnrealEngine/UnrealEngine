// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "rdftests/TestRigDefinitionReaderWriter.h"

namespace {

template<typename TReaderWriterPair>
class TextureMapTypeReaderWriterTest : public RigDefinitionReaderWriterTest<TReaderWriterPair> {};

}  // namespace

using TReaderWriterPairs =
    ::testing::Types<std::tuple<rdf::RigDefinitionBinaryStreamReaderImpl, rdf::RigDefinitionBinaryStreamWriterImpl>,
                     std::tuple<rdf::RigDefinitionJSONStreamReaderImpl, rdf::RigDefinitionJSONStreamWriterImpl>>;
TYPED_TEST_SUITE(TextureMapTypeReaderWriterTest, TReaderWriterPairs, );

TYPED_TEST(TextureMapTypeReaderWriterTest, TextureMapTypeName) {
    const std::uint16_t index = 0U;
    const char* expected = "map_type_1";
    this->writer->setTextureMapTypeName(index, expected);
    this->writer->write();

    this->reader->read();
    auto actual = this->reader->getTextureMapTypeName(index);
    ASSERT_STREQ(actual, expected);
    ASSERT_EQ(1U, this->reader->getTextureMapTypeCount());
}

TYPED_TEST(TextureMapTypeReaderWriterTest, ClearTextureMapTypes) {
    this->writer->setTextureMapTypeName(3U, "map_type_4");
    this->writer->setTextureMapTypeName(1U, "map_type_2");
    this->writer->clearTextureMapTypes();
    this->writer->write();

    this->reader->read();
    ASSERT_EQ(0U, this->reader->getTextureMapTypeCount());
}
