// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "rdftests/TestRigDefinitionReaderWriter.h"

namespace {

template<typename TReaderWriterPair>
class MixRegionReaderWriterTest : public RigDefinitionReaderWriterTest<TReaderWriterPair> {};

}  // namespace

using TReaderWriterPairs =
    ::testing::Types<std::tuple<rdf::RigDefinitionBinaryStreamReaderImpl, rdf::RigDefinitionBinaryStreamWriterImpl>,
                     std::tuple<rdf::RigDefinitionJSONStreamReaderImpl, rdf::RigDefinitionJSONStreamWriterImpl>>;
TYPED_TEST_SUITE(MixRegionReaderWriterTest, TReaderWriterPairs, );

TYPED_TEST(MixRegionReaderWriterTest, MixRegionName) {
    const std::uint16_t index = 0U;
    const char* expected = "mix_region_1";
    this->writer->setMixRegionName(index, expected);
    this->writer->write();

    this->reader->read();
    auto actual = this->reader->getMixRegionName(index);
    ASSERT_STREQ(actual, expected);
    ASSERT_EQ(1U, this->reader->getMixRegionCount());
}

TYPED_TEST(MixRegionReaderWriterTest, MixRegionJointIndices) {
    const std::uint16_t index = 0U;
    const std::vector<std::uint16_t> expected{1U, 2U, 3U};
    this->writer->setMixRegionJointIndices(index, expected.data(), static_cast<std::uint16_t>(expected.size()));
    this->writer->write();

    this->reader->read();
    auto actual = this->reader->getMixRegionJointIndices(index);
    ASSERT_ELEMENTS_EQ(actual, expected, expected.size());
    ASSERT_EQ(1U, this->reader->getMixRegionCount());
}

TYPED_TEST(MixRegionReaderWriterTest, MixRegionJointWeights) {
    const std::uint16_t index = 0U;
    const std::vector<float> expected{1.0f, 1.0f, 0.5f};
    this->writer->setMixRegionJointWeights(index, expected.data(), static_cast<std::uint16_t>(expected.size()));
    this->writer->write();

    this->reader->read();
    auto actual = this->reader->getMixRegionJointWeights(index);
    ASSERT_ELEMENTS_EQ(actual, expected, expected.size());
    ASSERT_EQ(1U, this->reader->getMixRegionCount());
}

TYPED_TEST(MixRegionReaderWriterTest, MixRegionSplitMapIndices) {
    const std::uint16_t index = 0U;
    const std::vector<std::uint16_t> expected{1U, 2U, 3U, 4U, 5U, 6U, 7U};
    this->writer->setMixRegionSplitMapIndices(index, expected.data(), static_cast<std::uint16_t>(expected.size()));
    this->writer->write();

    this->reader->read();
    auto actual = this->reader->getMixRegionSplitMapIndices(index);
    ASSERT_ELEMENTS_EQ(actual, expected, expected.size());
    ASSERT_EQ(1U, this->reader->getMixRegionCount());
}

TYPED_TEST(MixRegionReaderWriterTest, ClearMixRegions) {
    this->writer->setMixRegionName(3U, "mix_reg_4");
    this->writer->setMixRegionName(1U, "mix_reg_2");
    this->writer->clearMixRegions();
    this->writer->write();

    this->reader->read();
    ASSERT_EQ(0U, this->reader->getMixRegionCount());
}
