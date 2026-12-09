// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "rdftests/TestRigDefinitionReaderWriter.h"

namespace {

template<typename TReaderWriterPair>
class TextureMaskReaderWriterTest : public RigDefinitionReaderWriterTest<TReaderWriterPair> {};

}  // namespace

using TReaderWriterPairs =
    ::testing::Types<std::tuple<rdf::RigDefinitionBinaryStreamReaderImpl, rdf::RigDefinitionBinaryStreamWriterImpl>,
                     std::tuple<rdf::RigDefinitionJSONStreamReaderImpl, rdf::RigDefinitionJSONStreamWriterImpl>>;
TYPED_TEST_SUITE(TextureMaskReaderWriterTest, TReaderWriterPairs, );

TYPED_TEST(TextureMaskReaderWriterTest, TextureMaskName) {
    const std::uint16_t index = 0U;
    const char* expected = "mask_1";
    this->writer->setTextureMaskName(index, expected);
    this->writer->write();

    this->reader->read();
    auto actual = this->reader->getTextureMaskName(index);
    ASSERT_STREQ(actual, expected);
    ASSERT_EQ(1U, this->reader->getTextureMaskCount());
}

TYPED_TEST(TextureMaskReaderWriterTest, ClearTextureMasks) {
    this->writer->setTextureMaskName(3U, "mask_4");
    this->writer->setTextureMaskName(1U, "mask_2");
    this->writer->clearTextureMasks();
    this->writer->write();

    this->reader->read();
    ASSERT_EQ(0U, this->reader->getTextureMaskCount());
}
