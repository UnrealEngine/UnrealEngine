// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "rdftests/TestRigDefinitionReaderWriter.h"

namespace {

template<typename TReaderWriterPair>
class PSDNetReaderWriterTest : public RigDefinitionReaderWriterTest<TReaderWriterPair> {};

}  // namespace

using TReaderWriterPairs =
    ::testing::Types<std::tuple<rdf::RigDefinitionBinaryStreamReaderImpl, rdf::RigDefinitionBinaryStreamWriterImpl>,
                     std::tuple<rdf::RigDefinitionJSONStreamReaderImpl, rdf::RigDefinitionJSONStreamWriterImpl>>;
TYPED_TEST_SUITE(PSDNetReaderWriterTest, TReaderWriterPairs, );

TYPED_TEST(PSDNetReaderWriterTest, PSDNetName) {
    const std::uint16_t index = 2U;
    const char* expected = "psd_net_0";
    this->writer->setPSDNetName(index, expected);
    this->writer->write();

    this->reader->read();
    auto actual = this->reader->getPSDNetName(index);
    ASSERT_STREQ(actual, expected);
    ASSERT_EQ(3U, this->reader->getPSDNetCount());
}

TYPED_TEST(PSDNetReaderWriterTest, PSDNetInputExpressionIndices) {
    const std::uint16_t index = 0U;
    const std::vector<std::uint16_t> expected{1U, 2U, 3U, 4U, 5U, 6U, 7U};
    this->writer->setPSDNetInputExpressionIndices(index, expected.data(), static_cast<std::uint16_t>(expected.size()));
    this->writer->write();

    this->reader->read();
    auto actual = this->reader->getPSDNetInputExpressionIndices(index);
    ASSERT_ELEMENTS_EQ(actual, expected, expected.size());
    ASSERT_EQ(1U, this->reader->getPSDNetCount());
}

TYPED_TEST(PSDNetReaderWriterTest, PSDNetOutputExpressionIndex) {
    const std::uint16_t index = 0U;
    const std::uint16_t expected = 2U;
    this->writer->setPSDNetOutputExpressionIndex(index, expected);
    this->writer->write();

    this->reader->read();
    auto actual = this->reader->getPSDNetOutputExpressionIndex(index);
    ASSERT_EQ(actual, expected);
    ASSERT_EQ(1U, this->reader->getPSDNetCount());
}

TYPED_TEST(PSDNetReaderWriterTest, PSDNetValues) {
    const std::uint16_t index = 0U;
    const std::vector<float> expected{0.1f, 0.2f, 0.3f, 0.4f};
    this->writer->setPSDNetValues(index, expected.data(), static_cast<std::uint16_t>(expected.size()));
    this->writer->write();

    this->reader->read();
    auto actual = this->reader->getPSDNetValues(index);
    ASSERT_ELEMENTS_EQ(actual, expected, expected.size());
    ASSERT_EQ(1U, this->reader->getPSDNetCount());
}

TYPED_TEST(PSDNetReaderWriterTest, PSDNetPSDDefinitionIndex) {
    const std::uint16_t index = 0U;
    const std::uint16_t expected = 4U;
    this->writer->setPSDNetPSDDefinitionIndex(index, expected);
    this->writer->write();

    this->reader->read();
    auto actual = this->reader->getPSDNetPSDDefinitionIndex(index);
    ASSERT_EQ(actual, expected);
    ASSERT_EQ(1U, this->reader->getPSDNetCount());
}

TYPED_TEST(PSDNetReaderWriterTest, ClearPSDNets) {
    this->writer->setPSDNetOutputExpressionIndex(3U, 0U);
    this->writer->setPSDNetOutputExpressionIndex(1U, 1U);
    this->writer->clearPSDNets();
    this->writer->write();

    this->reader->read();
    ASSERT_EQ(0U, this->reader->getPSDNetCount());
}
