// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "rdftests/TestRigDefinitionReaderWriter.h"

namespace {

template<typename TReaderWriterPair>
class PSDDefinitionReaderWriterTest : public RigDefinitionReaderWriterTest<TReaderWriterPair> {};

}  // namespace

using TReaderWriterPairs =
    ::testing::Types<std::tuple<rdf::RigDefinitionBinaryStreamReaderImpl, rdf::RigDefinitionBinaryStreamWriterImpl>,
                     std::tuple<rdf::RigDefinitionJSONStreamReaderImpl, rdf::RigDefinitionJSONStreamWriterImpl>>;
TYPED_TEST_SUITE(PSDDefinitionReaderWriterTest, TReaderWriterPairs, );

TYPED_TEST(PSDDefinitionReaderWriterTest, PSDDefinitionName) {
    const std::uint16_t index = 3U;
    const char* expected = "psd_definition_0";
    this->writer->setPSDDefinitionName(index, expected);
    this->writer->write();

    this->reader->read();
    auto actual = this->reader->getPSDDefinitionName(index);
    ASSERT_STREQ(actual, expected);
    ASSERT_EQ(4U, this->reader->getPSDDefinitionCount());
}

TYPED_TEST(PSDDefinitionReaderWriterTest, PSDDefinitionLayer) {
    const std::uint16_t index = 0U;
    const std::uint16_t expected = 4U;
    this->writer->setPSDDefinitionLayer(index, expected);
    this->writer->write();

    this->reader->read();
    auto actual = this->reader->getPSDDefinitionLayer(index);
    ASSERT_EQ(actual, expected);
    ASSERT_EQ(1U, this->reader->getPSDDefinitionCount());
}

TYPED_TEST(PSDDefinitionReaderWriterTest, PSDDefinitionComplexExpression) {
    const std::uint16_t index = 0U;
    const std::uint16_t expected = 25U;
    this->writer->setPSDDefinitionComplexExpressionIndex(index, expected);
    this->writer->write();

    this->reader->read();
    auto actual = this->reader->getPSDDefinitionComplexExpressionIndex(index);
    ASSERT_EQ(actual, expected);
    ASSERT_EQ(1U, this->reader->getPSDDefinitionCount());
}

TYPED_TEST(PSDDefinitionReaderWriterTest, PSDDefinitionTargetExpression) {
    const std::uint16_t index = 0U;
    const std::uint16_t expected = 0U;
    this->writer->setPSDDefinitionTargetExpressionIndex(index, expected);
    this->writer->write();

    this->reader->read();
    auto actual = this->reader->getPSDDefinitionTargetExpressionIndex(index);
    ASSERT_EQ(actual, expected);
    ASSERT_EQ(1U, this->reader->getPSDDefinitionCount());
}

TYPED_TEST(PSDDefinitionReaderWriterTest, PSDDefinitionCorrectiveExpression) {
    const std::uint16_t index = 0U;
    const std::uint16_t expected = 7U;
    this->writer->setPSDDefinitionCorrectiveExpressionIndex(index, expected);
    this->writer->write();

    this->reader->read();
    auto actual = this->reader->getPSDDefinitionCorrectiveExpressionIndex(index);
    ASSERT_EQ(actual, expected);
    ASSERT_EQ(1U, this->reader->getPSDDefinitionCount());
}

TYPED_TEST(PSDDefinitionReaderWriterTest, PSDDefinition) {
    const std::uint16_t index1 = 2U;
    const std::uint16_t index2 = 5U;
    const char* name = "psd_definition_3";
    const std::uint16_t layer = 7U;
    const std::uint16_t complex = 5U;
    const std::uint16_t corrective = 2U;
    const std::uint16_t target = 1U;
    this->writer->setPSDDefinitionName(index1, name);
    this->writer->setPSDDefinitionLayer(index1, layer);
    this->writer->setPSDDefinitionComplexExpressionIndex(index1, complex);
    this->writer->setPSDDefinitionCorrectiveExpressionIndex(index1, corrective);
    this->writer->setPSDDefinitionTargetExpressionIndex(index1, target);
    this->writer->setPSDDefinitionTargetExpressionIndex(index2, target);

    this->writer->write();

    this->reader->read();

    ASSERT_STREQ(this->reader->getPSDDefinitionName(index1), name);
    ASSERT_EQ(this->reader->getPSDDefinitionLayer(index1), layer);
    ASSERT_EQ(this->reader->getPSDDefinitionComplexExpressionIndex(index1), complex);
    ASSERT_EQ(this->reader->getPSDDefinitionCorrectiveExpressionIndex(index1), corrective);
    ASSERT_EQ(this->reader->getPSDDefinitionTargetExpressionIndex(index1), target);
    ASSERT_EQ(this->reader->getPSDDefinitionTargetExpressionIndex(index2), target);

    ASSERT_EQ(6U, this->reader->getPSDDefinitionCount());
}

TYPED_TEST(PSDDefinitionReaderWriterTest, ClearPSDDefinitions) {
    this->writer->setPSDDefinitionName(7U, "psd_definition_8");
    this->writer->setPSDDefinitionLayer(7U, 3U);
    this->writer->clearPSDDefinitions();
    this->writer->write();

    this->reader->read();
    ASSERT_EQ(0U, this->reader->getPSDDefinitionCount());
}
