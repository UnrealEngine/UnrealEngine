// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "rdftests/TestRigDefinitionReaderWriter.h"

namespace {

template<typename TReaderWriterPair>
class ShaderReaderWriterTest : public RigDefinitionReaderWriterTest<TReaderWriterPair> {};

}  // namespace

using TReaderWriterPairs =
    ::testing::Types<std::tuple<rdf::RigDefinitionBinaryStreamReaderImpl, rdf::RigDefinitionBinaryStreamWriterImpl>,
                     std::tuple<rdf::RigDefinitionJSONStreamReaderImpl, rdf::RigDefinitionJSONStreamWriterImpl>>;
TYPED_TEST_SUITE(ShaderReaderWriterTest, TReaderWriterPairs, );

TYPED_TEST(ShaderReaderWriterTest, ShaderName) {
    const std::uint16_t index = 0U;
    const char* expected = "shader_1";
    this->writer->setShaderName(index, expected);
    this->writer->write();

    this->reader->read();
    auto actual = this->reader->getShaderName(index);
    ASSERT_STREQ(actual, expected);
    ASSERT_EQ(1U, this->reader->getShaderCount());
}

TYPED_TEST(ShaderReaderWriterTest, ShaderType) {
    const std::uint16_t index = 0U;
    const rdf::ShaderType expected = rdf::ShaderType::DX11;
    this->writer->setShaderType(index, expected);
    this->writer->write();

    this->reader->read();
    auto actual = this->reader->getShaderType(index);
    ASSERT_EQ(actual, expected);
    ASSERT_EQ(1U, this->reader->getShaderCount());
}

TYPED_TEST(ShaderReaderWriterTest, ShaderParameterIndices) {
    const std::uint16_t index = 0U;
    const std::vector<std::uint16_t> expected{1U, 2U, 4U, 5U};
    this->writer->setShaderParameterIndices(index, expected.data(), static_cast<std::uint16_t>(expected.size()));
    this->writer->write();

    this->reader->read();
    auto actual = this->reader->getShaderParameterIndices(index);
    ASSERT_ELEMENTS_EQ(actual, expected, expected.size());
    ASSERT_EQ(1U, this->reader->getShaderCount());
}

TYPED_TEST(ShaderReaderWriterTest, ShaderInputIndices) {
    const std::uint16_t index = 0U;
    const std::vector<std::uint16_t> expected{1U, 2U, 4U, 5U};
    this->writer->setShaderInputIndices(index, expected.data(), static_cast<std::uint16_t>(expected.size()));
    this->writer->write();

    this->reader->read();
    auto actual = this->reader->getShaderInputIndices(index);
    ASSERT_ELEMENTS_EQ(actual, expected, expected.size());
    ASSERT_EQ(1U, this->reader->getShaderCount());
}

TYPED_TEST(ShaderReaderWriterTest, ShaderParameterName) {
    const std::uint16_t index = 0U;
    const char* expected = "shader_param_1";
    this->writer->setShaderParameterName(index, expected);
    this->writer->write();

    this->reader->read();
    auto actual = this->reader->getShaderParameterName(index);
    ASSERT_STREQ(actual, expected);
    ASSERT_EQ(1U, this->reader->getShaderParameterCount());
}

TYPED_TEST(ShaderReaderWriterTest, ShaderParameterValue) {
    const std::uint16_t index = 0U;
    const float expected = 0.0f;
    this->writer->setShaderParameterValue(index, expected);
    this->writer->write();

    this->reader->read();
    auto actual = this->reader->getShaderParameterValue(index);
    ASSERT_EQ(actual, expected);
    ASSERT_EQ(1U, this->reader->getShaderParameterCount());
}

TYPED_TEST(ShaderReaderWriterTest, ShaderShaderInputName) {
    const std::uint16_t index = 0U;
    const char* expected = "shader_input_1";
    this->writer->setShaderInputName(index, expected);
    this->writer->write();

    this->reader->read();
    auto actual = this->reader->getShaderInputName(index);
    ASSERT_STREQ(actual, expected);
    ASSERT_EQ(1U, this->reader->getShaderInputCount());
}

TYPED_TEST(ShaderReaderWriterTest, ShaderInputTextureMapTypeIndex) {
    const std::uint16_t index = 0U;
    const std::uint16_t expected = 1U;
    this->writer->setShaderInputTextureMapTypeIndex(index, expected);
    this->writer->write();

    this->reader->read();
    auto actual = this->reader->getShaderInputTextureMapTypeIndex(index);
    ASSERT_EQ(actual, expected);
    ASSERT_EQ(1U, this->reader->getShaderInputCount());
}

TYPED_TEST(ShaderReaderWriterTest, ClearShaders) {
    this->writer->setShaderName(3U, "shader_4");
    this->writer->setShaderName(1U, "shader_2");
    this->writer->clearShaders();
    this->writer->write();

    this->reader->read();
    ASSERT_EQ(0U, this->reader->getShaderCount());
}

TYPED_TEST(ShaderReaderWriterTest, ClearShaderParameters) {
    this->writer->setShaderParameterName(3U, "shader_param_4");
    this->writer->setShaderParameterName(1U, "shader_param_2");
    this->writer->clearShaderParameters();
    this->writer->write();

    this->reader->read();
    ASSERT_EQ(0U, this->reader->getShaderParameterCount());
}

TYPED_TEST(ShaderReaderWriterTest, ClearShaderInputs) {
    this->writer->setShaderInputName(3U, "shader_input_4");
    this->writer->setShaderInputName(1U, "shader_input_2");
    this->writer->clearShaderInputs();
    this->writer->write();

    this->reader->read();
    ASSERT_EQ(0U, this->reader->getShaderInputCount());
}
