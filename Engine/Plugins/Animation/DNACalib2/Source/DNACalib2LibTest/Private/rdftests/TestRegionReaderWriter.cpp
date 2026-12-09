// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "rdftests/TestRigDefinitionReaderWriter.h"
#include <cstdint>

namespace {

template<typename TReaderWriterPair>
class RegionReaderWriter : public RigDefinitionReaderWriterTest<TReaderWriterPair> {};

}  // namespace

using TReaderWriterPairs =
    ::testing::Types<std::tuple<rdf::RigDefinitionBinaryStreamReaderImpl, rdf::RigDefinitionBinaryStreamWriterImpl>,
                     std::tuple<rdf::RigDefinitionJSONStreamReaderImpl, rdf::RigDefinitionJSONStreamWriterImpl>>;
TYPED_TEST_SUITE(RegionReaderWriter, TReaderWriterPairs, );

TYPED_TEST(RegionReaderWriter, RegionName) {
    const std::uint16_t index = 0U;
    const char* expected = "region_1";
    this->writer->setRegionName(index, expected);
    this->writer->write();

    this->reader->read();
    auto actual = this->reader->getRegionName(index);
    ASSERT_STREQ(actual, expected);
    ASSERT_EQ(1U, this->reader->getRegionCount());
}

TYPED_TEST(RegionReaderWriter, RegionJoints) {
    const std::uint16_t index = 0U;
    const std::vector<std::uint16_t> expected{1U, 2U, 3U, 4U, 5U, 6U, 7U};
    this->writer->setRegionJointIndices(index, expected.data(), static_cast<std::uint16_t>(expected.size()));
    this->writer->write();

    this->reader->read();
    auto actual = this->reader->getRegionJointIndices(index);
    ASSERT_ELEMENTS_EQ(actual, expected, expected.size());
    ASSERT_EQ(1U, this->reader->getRegionCount());
}

TYPED_TEST(RegionReaderWriter, ClearRegions) {
    this->writer->setRegionName(3U, "region_4");
    this->writer->setRegionName(1U, "region_2");
    this->writer->clearRegions();
    this->writer->write();

    this->reader->read();
    ASSERT_EQ(0U, this->reader->getRegionCount());
}
