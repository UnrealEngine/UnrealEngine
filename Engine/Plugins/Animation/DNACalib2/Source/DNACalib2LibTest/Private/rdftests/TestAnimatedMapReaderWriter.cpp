// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "rdftests/TestRigDefinitionReaderWriter.h"

namespace {

template<typename TReaderWriterPair>
class AnimatedMapReaderWriterTest : public RigDefinitionReaderWriterTest<TReaderWriterPair> {};

}  // namespace

using TReaderWriterPairs =
    ::testing::Types<std::tuple<rdf::RigDefinitionBinaryStreamReaderImpl, rdf::RigDefinitionBinaryStreamWriterImpl>,
                     std::tuple<rdf::RigDefinitionJSONStreamReaderImpl, rdf::RigDefinitionJSONStreamWriterImpl>>;
TYPED_TEST_SUITE(AnimatedMapReaderWriterTest, TReaderWriterPairs, );

TYPED_TEST(AnimatedMapReaderWriterTest, AnimatedMapTextureMapIndex) {
    const std::uint16_t index = 0U;
    const std::uint16_t expected = 2U;
    this->writer->setAnimatedMapTextureMapIndex(index, expected);
    this->writer->write();

    this->reader->read();
    auto actual = this->reader->getAnimatedMapTextureMapIndex(index);
    ASSERT_EQ(actual, expected);
    ASSERT_EQ(1U, this->reader->getAnimatedMapCount());
}

TYPED_TEST(AnimatedMapReaderWriterTest, AnimatedMapTextureMaskIndices) {
    const std::uint16_t index = 0U;
    const std::vector<std::uint16_t> expected{1U, 2U, 3U, 4U};
    this->writer->setAnimatedMapTextureMaskIndices(index, expected.data(), static_cast<std::uint16_t>(expected.size()));
    this->writer->write();

    this->reader->read();
    auto actual = this->reader->getAnimatedMapTextureMaskIndices(index);
    ASSERT_ELEMENTS_EQ(actual, expected, expected.size());
    ASSERT_EQ(1U, this->reader->getAnimatedMapCount());
}

TYPED_TEST(AnimatedMapReaderWriterTest, ClearAnimatedMaps) {
    this->writer->setAnimatedMapTextureMapIndex(3U, 3U);
    this->writer->setAnimatedMapTextureMapIndex(1U, 1U);
    this->writer->clearAnimatedMaps();
    this->writer->write();

    this->reader->read();
    ASSERT_EQ(0U, this->reader->getAnimatedMapCount());
}
