// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "rdftests/TestRigDefinitionReaderWriter.h"

namespace {

template<typename TReaderWriterPair>
class SplitMapReaderWriterTest : public RigDefinitionReaderWriterTest<TReaderWriterPair> {};

}  // namespace

using TReaderWriterPairs =
    ::testing::Types<std::tuple<rdf::RigDefinitionBinaryStreamReaderImpl, rdf::RigDefinitionBinaryStreamWriterImpl>,
                     std::tuple<rdf::RigDefinitionJSONStreamReaderImpl, rdf::RigDefinitionJSONStreamWriterImpl>>;
TYPED_TEST_SUITE(SplitMapReaderWriterTest, TReaderWriterPairs, );

TYPED_TEST(SplitMapReaderWriterTest, SplitMapName) {
    const std::uint16_t index = 0U;
    const char* expected = "split_map_9";
    this->writer->setSplitMapName(index, expected);
    this->writer->write();

    this->reader->read();
    auto actual = this->reader->getSplitMapName(index);
    ASSERT_STREQ(actual, expected);
    ASSERT_EQ(1U, this->reader->getSplitMapCount());
}

TYPED_TEST(SplitMapReaderWriterTest, SplitMapMeshIndex) {
    const std::uint16_t index = 0U;
    const std::uint16_t expected = 3U;
    this->writer->setSplitMapMeshIndex(index, expected);
    this->writer->write();

    this->reader->read();
    auto actual = this->reader->getSplitMapMeshIndex(index);
    ASSERT_EQ(actual, expected);
    ASSERT_EQ(1U, this->reader->getSplitMapCount());
}

TYPED_TEST(SplitMapReaderWriterTest, SplitMapWeights) {
    const std::uint16_t index = 0U;
    const std::vector<float> expected{1.0f, 2.0f, 3.0f, 4.0f};
    this->writer->setSplitMapWeights(index, expected.data(), static_cast<std::uint32_t>(expected.size()));
    this->writer->write();

    this->reader->read();
    auto actual = this->reader->getSplitMapWeights(index);
    ASSERT_ELEMENTS_EQ(actual, expected, expected.size());
    ASSERT_EQ(1U, this->reader->getSplitMapCount());
}

TYPED_TEST(SplitMapReaderWriterTest, SplitMapWeightsExceeding16Bit) {
    const std::uint16_t index = 0U;
    const std::uint32_t count = 96000U;
    std::vector<float> expected(count);
    for (std::uint32_t i = 0U; i < count; ++i) {
        expected[i] = static_cast<float>(i % 100U) / 100.0f;
    }
    this->writer->setSplitMapWeights(index, expected.data(), count);
    this->writer->write();

    this->reader->read();
    auto actual = this->reader->getSplitMapWeights(index);
    ASSERT_EQ(static_cast<std::uint32_t>(actual.size()), count);
    ASSERT_ELEMENTS_EQ(actual, expected, expected.size());
    ASSERT_EQ(1U, this->reader->getSplitMapCount());
}

TYPED_TEST(SplitMapReaderWriterTest, ClearSplitMaps) {
    this->writer->setSplitMapName(0U, "split_map_1");
    this->writer->setSplitMapMeshIndex(0U, 2U);
    this->writer->clearSplitMaps();
    this->writer->write();

    this->reader->read();
    ASSERT_EQ(0U, this->reader->getSplitMapCount());
}
