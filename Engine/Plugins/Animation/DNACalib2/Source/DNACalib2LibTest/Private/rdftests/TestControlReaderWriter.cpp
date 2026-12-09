// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "rdftests/TestRigDefinitionReaderWriter.h"

namespace {

template<typename TReaderWriterPair>
class ControlReaderWriterTest : public RigDefinitionReaderWriterTest<TReaderWriterPair> {};

}  // namespace

using TReaderWriterPairs =
    ::testing::Types<std::tuple<rdf::RigDefinitionBinaryStreamReaderImpl, rdf::RigDefinitionBinaryStreamWriterImpl>,
                     std::tuple<rdf::RigDefinitionJSONStreamReaderImpl, rdf::RigDefinitionJSONStreamWriterImpl>>;
TYPED_TEST_SUITE(ControlReaderWriterTest, TReaderWriterPairs, );

TYPED_TEST(ControlReaderWriterTest, GUIControlName) {
    const std::uint16_t index = 0U;
    const char* expected = "gui_ctrl_1";
    this->writer->setGUIControlName(index, expected);
    this->writer->write();

    this->reader->read();
    auto actual = this->reader->getGUIControlName(index);
    ASSERT_STREQ(actual, expected);
    ASSERT_EQ(1U, this->reader->getGUIControlCount());
}

TYPED_TEST(ControlReaderWriterTest, GUIControlFromValue) {
    const std::uint16_t index = 0U;
    const float expected = -1.0f;
    this->writer->setGUIControlFromValue(index, expected);
    this->writer->write();

    this->reader->read();
    auto actual = this->reader->getGUIControlFromValue(index);
    ASSERT_EQ(actual, expected);
    ASSERT_EQ(1U, this->reader->getGUIControlCount());
}

TYPED_TEST(ControlReaderWriterTest, GUIControlToValue) {
    const std::uint16_t index = 0U;
    const float expected = 1.0f;
    this->writer->setGUIControlToValue(index, expected);
    this->writer->write();

    this->reader->read();
    auto actual = this->reader->getGUIControlToValue(index);
    ASSERT_EQ(actual, expected);
    ASSERT_EQ(1U, this->reader->getGUIControlCount());
}

TYPED_TEST(ControlReaderWriterTest, ControlName) {
    const std::uint16_t index = 0U;
    const char* expected = "raw_ctrl_1";
    this->writer->setControlName(index, expected);
    this->writer->write();

    this->reader->read();
    auto actual = this->reader->getControlName(index);
    ASSERT_STREQ(actual, expected);
    ASSERT_EQ(1U, this->reader->getControlCount());
}

TYPED_TEST(ControlReaderWriterTest, ControlType) {
    const std::uint16_t index = 0U;
    rdf::ControlType expected = rdf::ControlType::Raw;
    this->writer->setControlType(index, expected);
    this->writer->write();

    this->reader->read();
    auto actual = this->reader->getControlType(index);
    ASSERT_EQ(actual, expected);
    ASSERT_EQ(1U, this->reader->getControlCount());
}

TYPED_TEST(ControlReaderWriterTest, ControlExportedToRig) {
    const std::uint16_t index = 0U;
    const bool expected = true;
    this->writer->setControlExportedToRig(index, expected);
    this->writer->write();

    this->reader->read();
    auto actual = this->reader->getControlExportedToRig(index);
    ASSERT_EQ(actual, expected);
    ASSERT_EQ(1U, this->reader->getControlCount());
}

TYPED_TEST(ControlReaderWriterTest, ControlFromValue) {
    const std::uint16_t index = 0U;
    const float expected = 0.0f;
    this->writer->setControlFromValue(index, expected);
    this->writer->write();

    this->reader->read();
    auto actual = this->reader->getControlFromValue(index);
    ASSERT_EQ(actual, expected);
    ASSERT_EQ(1U, this->reader->getControlCount());
}

TYPED_TEST(ControlReaderWriterTest, ControlToValue) {
    const std::uint16_t index = 0U;
    const float expected = 1.0f;
    this->writer->setControlToValue(index, expected);
    this->writer->write();

    this->reader->read();
    auto actual = this->reader->getControlToValue(index);
    ASSERT_EQ(actual, expected);
    ASSERT_EQ(1U, this->reader->getControlCount());
}

TYPED_TEST(ControlReaderWriterTest, GUIToRawInputIndex) {
    const std::uint16_t index = 0U;
    const std::uint16_t expected = 2U;
    this->writer->setGUIToRawInputIndex(index, expected);
    this->writer->write();

    this->reader->read();
    auto actual = this->reader->getGUIToRawInputIndex(index);
    ASSERT_EQ(actual, expected);
    ASSERT_EQ(1U, this->reader->getGUIToRawCount());
}

TYPED_TEST(ControlReaderWriterTest, GUIToRawOutputIndex) {
    const std::uint16_t index = 0U;
    const std::uint16_t expected = 5U;
    this->writer->setGUIToRawOutputIndex(index, expected);
    this->writer->write();

    this->reader->read();
    auto actual = this->reader->getGUIToRawOutputIndex(index);
    ASSERT_EQ(actual, expected);
    ASSERT_EQ(1U, this->reader->getGUIToRawCount());
}

TYPED_TEST(ControlReaderWriterTest, GUIToRawFromValue) {
    const std::uint16_t index = 0U;
    const float expected = 0.0f;
    this->writer->setGUIToRawFromValue(index, expected);
    this->writer->write();

    this->reader->read();
    auto actual = this->reader->getGUIToRawFromValue(index);
    ASSERT_EQ(actual, expected);
    ASSERT_EQ(1U, this->reader->getGUIToRawCount());
}

TYPED_TEST(ControlReaderWriterTest, GUIToRawToValue) {
    const std::uint16_t index = 0U;
    const float expected = 1.0f;
    this->writer->setGUIToRawToValue(index, expected);
    this->writer->write();

    this->reader->read();
    auto actual = this->reader->getGUIToRawToValue(index);
    ASSERT_EQ(actual, expected);
    ASSERT_EQ(1U, this->reader->getGUIToRawCount());
}

TYPED_TEST(ControlReaderWriterTest, GUIToRawSlopeValue) {
    const std::uint16_t index = 0U;
    const float expected = 1.0f;
    this->writer->setGUIToRawSlopeValue(index, expected);
    this->writer->write();

    this->reader->read();
    auto actual = this->reader->getGUIToRawSlopeValue(index);
    ASSERT_EQ(actual, expected);
    ASSERT_EQ(1U, this->reader->getGUIToRawCount());
}

TYPED_TEST(ControlReaderWriterTest, GUIToRawCutValue) {
    const std::uint16_t index = 0U;
    const float expected = 0.0f;
    this->writer->setGUIToRawCutValue(index, expected);
    this->writer->write();

    this->reader->read();
    auto actual = this->reader->getGUIToRawCutValue(index);
    ASSERT_EQ(actual, expected);
    ASSERT_EQ(1U, this->reader->getGUIToRawCount());
}

TYPED_TEST(ControlReaderWriterTest, ClearGUIControls) {
    this->writer->setGUIControlName(3U, "gui_ctrl_4");
    this->writer->setGUIControlName(1U, "gui_ctrl_2");
    this->writer->clearGUIControls();
    this->writer->write();

    this->reader->read();
    ASSERT_EQ(0U, this->reader->getGUIControlCount());
}

TYPED_TEST(ControlReaderWriterTest, ClearRawControls) {
    this->writer->setControlName(3U, "raw_ctrl_4");
    this->writer->setControlName(1U, "raw_ctrl_2");
    this->writer->clearControls();
    this->writer->write();

    this->reader->read();
    ASSERT_EQ(0U, this->reader->getControlCount());
}

TYPED_TEST(ControlReaderWriterTest, ClearGUIToRaw) {
    this->writer->setGUIToRawInputIndex(3U, 2U);
    this->writer->setGUIToRawInputIndex(1U, 2U);
    this->writer->clearGUIToRaw();
    this->writer->write();

    this->reader->read();
    ASSERT_EQ(0U, this->reader->getGUIToRawCount());
}
