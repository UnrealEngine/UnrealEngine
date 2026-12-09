// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "rdftests/TestRigDefinitionReaderWriter.h"

namespace {

template<typename TReaderWriterPair>
class DescriptorReaderWriterTest : public RigDefinitionReaderWriterTest<TReaderWriterPair> {};

}  // namespace

using TReaderWriterPairs =
    ::testing::Types<std::tuple<rdf::RigDefinitionBinaryStreamReaderImpl, rdf::RigDefinitionBinaryStreamWriterImpl>,
                     std::tuple<rdf::RigDefinitionJSONStreamReaderImpl, rdf::RigDefinitionJSONStreamWriterImpl>>;
TYPED_TEST_SUITE(DescriptorReaderWriterTest, TReaderWriterPairs, );

TYPED_TEST(DescriptorReaderWriterTest, DBComplexity) {
    const char* expected = "B1";
    this->writer->setDBComplexity(expected);
    this->writer->write();

    this->reader->read();
    auto actual = this->reader->getDBComplexity();
    ASSERT_STREQ(actual, expected);
}

TYPED_TEST(DescriptorReaderWriterTest, DBName) {
    const char* expected = "MH_DB";
    this->writer->setDBName(expected);
    this->writer->write();

    this->reader->read();
    auto actual = this->reader->getDBName();
    ASSERT_STREQ(actual, expected);
}

TYPED_TEST(DescriptorReaderWriterTest, RotationSequence) {
    const auto expected = rdf::RotationSequence::zxy;
    this->writer->setRotationSequence(expected);
    this->writer->write();

    this->reader->read();
    auto actual = this->reader->getRotationSequence();
    ASSERT_EQ(actual, expected);
}

TYPED_TEST(DescriptorReaderWriterTest, RotationSign) {
    const rdf::RotationSign expected{rdf::RotationDirection::negative,
                                     rdf::RotationDirection::positive,
                                     rdf::RotationDirection::negative};
    this->writer->setRotationSign(expected);
    this->writer->write();

    this->reader->read();
    auto actual = this->reader->getRotationSign();
    ASSERT_EQ(actual, expected);
}

TYPED_TEST(DescriptorReaderWriterTest, FaceWindingOrder) {
    const auto expected = rdf::FaceWindingOrder::cw;
    this->writer->setFaceWindingOrder(expected);
    this->writer->write();

    this->reader->read();
    auto actual = this->reader->getFaceWindingOrder();
    ASSERT_EQ(actual, expected);
}
