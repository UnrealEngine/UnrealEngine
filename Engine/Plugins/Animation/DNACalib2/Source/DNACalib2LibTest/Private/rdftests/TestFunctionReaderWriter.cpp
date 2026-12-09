// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "rdftests/TestRigDefinitionReaderWriter.h"

namespace {

template<typename TReaderWriterPair>
class FunctionReaderWriterTest : public RigDefinitionReaderWriterTest<TReaderWriterPair> {};

}  // namespace

using TReaderWriterPairs =
    ::testing::Types<std::tuple<rdf::RigDefinitionBinaryStreamReaderImpl, rdf::RigDefinitionBinaryStreamWriterImpl>,
                     std::tuple<rdf::RigDefinitionJSONStreamReaderImpl, rdf::RigDefinitionJSONStreamWriterImpl>>;
TYPED_TEST_SUITE(FunctionReaderWriterTest, TReaderWriterPairs, );

TYPED_TEST(FunctionReaderWriterTest, SplitExpressionFunctionSourceExpression) {
    const std::uint16_t index = 0U;
    const std::uint16_t expected = 4U;
    this->writer->setSplitExpressionFunctionSourceExpressionIndex(index, expected);
    this->writer->write();

    this->reader->read();
    auto actual = this->reader->getSplitExpressionFunctionSourceExpressionIndex(index);
    ASSERT_EQ(actual, expected);
    ASSERT_EQ(1U, this->reader->getSplitExpressionFunctionCount());
}

TYPED_TEST(FunctionReaderWriterTest, SplitExpressionFunctionSplitMaps) {
    const std::uint16_t index = 0U;
    const std::vector<std::uint16_t> expected{1U, 2U, 3U, 4U};
    this->writer->setSplitExpressionFunctionSplitMapIndices(index, expected.data(), static_cast<std::uint16_t>(expected.size()));
    this->writer->write();

    this->reader->read();
    auto actual = this->reader->getSplitExpressionFunctionSplitMapIndices(index);
    ASSERT_ELEMENTS_EQ(actual, expected, expected.size());
    ASSERT_EQ(1U, this->reader->getSplitExpressionFunctionCount());
}

TYPED_TEST(FunctionReaderWriterTest, SplitExpressionFunctionSplitJoints) {
    const std::uint16_t index = 0U;
    const std::vector<std::uint16_t> expected{1U, 2U, 3U, 4U};
    this->writer->setSplitExpressionFunctionSplitJointsIndices(index,
                                                               expected.data(),
                                                               static_cast<std::uint16_t>(expected.size()));
    this->writer->write();

    this->reader->read();
    auto actual = this->reader->getSplitExpressionFunctionSplitJointsIndices(index);
    ASSERT_ELEMENTS_EQ(actual, expected, expected.size());
    ASSERT_EQ(1U, this->reader->getSplitExpressionFunctionCount());
}

TYPED_TEST(FunctionReaderWriterTest, ClearSplitExpressionFunctions) {
    this->writer->setSplitExpressionFunctionSourceExpressionIndex(9U, 4U);
    this->writer->setSplitExpressionFunctionSourceExpressionIndex(2U, 4U);
    this->writer->clearSplitExpressionFunctions();
    this->writer->write();

    this->reader->read();
    ASSERT_EQ(0u, this->reader->getSplitExpressionFunctionCount());
}

TYPED_TEST(FunctionReaderWriterTest, SubtractExpressionFunctionMinuendExpression) {
    const std::uint16_t index = 3U;
    const std::uint16_t expected = 1U;
    this->writer->setSubtractExpressionFunctionMinuendExpressionIndex(index, expected);
    this->writer->write();

    this->reader->read();
    auto actual = this->reader->getSubtractExpressionFunctionMinuendExpressionIndex(index);
    ASSERT_EQ(actual, expected);
    ASSERT_EQ(4U, this->reader->getSubtractExpressionFunctionCount());
}

TYPED_TEST(FunctionReaderWriterTest, SubtractExpressionFunctionSubtrahendExpression) {
    const std::uint16_t index = 2U;
    const std::uint16_t expected = 14U;
    this->writer->setSubtractExpressionFunctionSubtrahendExpressionIndex(index, expected);
    this->writer->write();

    this->reader->read();
    auto actual = this->reader->getSubtractExpressionFunctionSubtrahendExpressionIndex(index);
    ASSERT_EQ(actual, expected);
    ASSERT_EQ(3U, this->reader->getSubtractExpressionFunctionCount());
}

TYPED_TEST(FunctionReaderWriterTest, SubtractExpressionFunctionMinuendMultiplier) {
    const std::uint16_t index = 0U;
    const float expected = 0.4f;
    this->writer->setSubtractExpressionFunctionMinuendMultiplier(index, expected);
    this->writer->write();

    this->reader->read();
    auto actual = this->reader->getSubtractExpressionFunctionMinuendMultiplier(index);
    ASSERT_EQ(actual, expected);
    ASSERT_EQ(1U, this->reader->getSubtractExpressionFunctionCount());
}

TYPED_TEST(FunctionReaderWriterTest, SubtractExpressionFunctionSubtrahendMultiplier) {
    const std::uint16_t index = 0U;
    const float expected = 5.9f;
    this->writer->setSubtractExpressionFunctionSubtrahendMultiplier(index, expected);
    this->writer->write();

    this->reader->read();
    auto actual = this->reader->getSubtractExpressionFunctionSubtrahendMultiplier(index);
    ASSERT_EQ(actual, expected);
    ASSERT_EQ(1U, this->reader->getSubtractExpressionFunctionCount());
}

TYPED_TEST(FunctionReaderWriterTest, ClearSubtractExpressionFunctions) {
    this->writer->setSubtractExpressionFunctionMinuendExpressionIndex(9U, 4U);
    this->writer->setSubtractExpressionFunctionMinuendMultiplier(2U, 0.4f);
    this->writer->clearSubtractExpressionFunctions();
    this->writer->write();

    this->reader->read();
    ASSERT_EQ(0u, this->reader->getSubtractExpressionFunctionCount());
}

TYPED_TEST(FunctionReaderWriterTest, SumExpressionFunctionExpressions) {
    const std::uint16_t index = 0U;
    const std::vector<std::uint16_t> expected{1U, 2U, 3U, 4U};
    this->writer->setSumExpressionFunctionExpressionIndices(index, expected.data(), static_cast<std::uint16_t>(expected.size()));
    this->writer->write();

    this->reader->read();
    auto actual = this->reader->getSumExpressionFunctionExpressionIndices(index);
    ASSERT_ELEMENTS_EQ(actual, expected, expected.size());
    ASSERT_EQ(1U, this->reader->getSumExpressionFunctionCount());
}

TYPED_TEST(FunctionReaderWriterTest, SumExpressionFunctionMultipliers) {
    const std::uint16_t index = 0U;
    const std::vector<float> expected{1.0f, 2.0f, 3.0f, 4.0f};
    this->writer->setSumExpressionFunctionMultipliers(index, expected.data(), static_cast<std::uint16_t>(expected.size()));
    this->writer->write();

    this->reader->read();
    auto actual = this->reader->getSumExpressionFunctionMultipliers(index);
    ASSERT_ELEMENTS_EQ(actual, expected, expected.size());
    ASSERT_EQ(1U, this->reader->getSumExpressionFunctionCount());
}

TYPED_TEST(FunctionReaderWriterTest, ClearSumExpressionFunctions) {
    const std::vector<float> multipliers{0.3f, 0.1f};
    this->writer->setSumExpressionFunctionMultipliers(2U, multipliers.data(), static_cast<std::uint16_t>(multipliers.size()));
    this->writer->clearSumExpressionFunctions();
    this->writer->write();

    this->reader->read();
    ASSERT_EQ(0U, this->reader->getSumExpressionFunctionCount());
}

TYPED_TEST(FunctionReaderWriterTest, PhaseExpressionFunctionSourceExpressionIndex) {
    const std::uint16_t index = 0U;
    const std::uint16_t expected = 10U;
    this->writer->setPhaseExpressionFunctionSourceExpressionIndex(index, expected);
    this->writer->write();

    this->reader->read();
    const auto actual = this->reader->getPhaseExpressionFunctionSourceExpressionIndex(index);
    ASSERT_EQ(actual, expected);
    ASSERT_EQ(1U, this->reader->getPhaseExpressionFunctionCount());
}

TYPED_TEST(FunctionReaderWriterTest, PhaseExpressionFunctionSourceExpressionPhase) {
    const std::uint16_t index = 0U;
    const std::uint16_t expected = 3U;
    this->writer->setPhaseExpressionFunctionSourceExpressionPhase(index, expected);
    this->writer->write();

    this->reader->read();
    const auto actual = this->reader->getPhaseExpressionFunctionSourceExpressionPhase(index);
    ASSERT_EQ(actual, expected);
    ASSERT_EQ(1U, this->reader->getPhaseExpressionFunctionCount());
}

TYPED_TEST(FunctionReaderWriterTest, ClearPhaseExpressionFunctions) {
    this->writer->setPhaseExpressionFunctionSourceExpressionIndex(2U, 0U);
    this->writer->clearPhaseExpressionFunctions();
    this->writer->write();

    this->reader->read();
    ASSERT_EQ(0U, this->reader->getPhaseExpressionFunctionCount());
}
