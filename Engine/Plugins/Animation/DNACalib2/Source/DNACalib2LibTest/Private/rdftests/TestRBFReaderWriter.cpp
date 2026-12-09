// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "rdftests/TestRigDefinitionReaderWriter.h"

namespace {

template<typename TReaderWriterPair>
class RBFReaderWriterTest : public RigDefinitionReaderWriterTest<TReaderWriterPair> {};

}  // namespace

using TReaderWriterPairs =
    ::testing::Types<std::tuple<rdf::RigDefinitionBinaryStreamReaderImpl, rdf::RigDefinitionBinaryStreamWriterImpl>,
                     std::tuple<rdf::RigDefinitionJSONStreamReaderImpl, rdf::RigDefinitionJSONStreamWriterImpl>>;
TYPED_TEST_SUITE(RBFReaderWriterTest, TReaderWriterPairs, );

TYPED_TEST(RBFReaderWriterTest, SolverName) {
    const std::uint16_t index = 0U;
    const char* expected = "Solver_1";
    this->writer->setRBFSolverName(index, expected);
    this->writer->write();

    this->reader->read();
    auto actual = this->reader->getRBFSolverName(index);
    ASSERT_STREQ(actual, expected);
    ASSERT_EQ(1U, this->reader->getRBFSolverCount());
}

TYPED_TEST(RBFReaderWriterTest, SolverType) {
    const std::uint16_t index = 0U;
    const rdf::RBFSolverType expected = rdf::RBFSolverType::Interpolative;
    this->writer->setRBFSolverType(index, expected);
    this->writer->write();

    this->reader->read();
    auto actual = this->reader->getRBFSolverType(index);
    ASSERT_EQ(actual, expected);
    ASSERT_EQ(1U, this->reader->getRBFSolverCount());
}

TYPED_TEST(RBFReaderWriterTest, SolverDistanceMethod) {
    const std::uint16_t index = 0U;
    const rdf::RBFDistanceMethod expected = rdf::RBFDistanceMethod::Quaternion;
    this->writer->setRBFSolverDistanceMethod(index, expected);
    this->writer->write();

    this->reader->read();
    auto actual = this->reader->getRBFSolverDistanceMethod(index);
    ASSERT_EQ(actual, expected);
    ASSERT_EQ(1U, this->reader->getRBFSolverCount());
}

TYPED_TEST(RBFReaderWriterTest, SolverFunctionType) {
    const std::uint16_t index = 0U;
    const rdf::RBFFunctionType expected = rdf::RBFFunctionType::Linear;
    this->writer->setRBFSolverFunctionType(index, expected);
    this->writer->write();

    this->reader->read();
    auto actual = this->reader->getRBFSolverFunctionType(index);
    ASSERT_EQ(actual, expected);
    ASSERT_EQ(1U, this->reader->getRBFSolverCount());
}

TYPED_TEST(RBFReaderWriterTest, SolverInputJointIndices) {
    const std::uint16_t index = 0U;
    const std::vector<std::uint16_t> expected{1U, 2U, 3U};
    this->writer->setRBFSolverInputJointIndices(index, expected.data(), static_cast<std::uint16_t>(expected.size()));
    this->writer->write();

    this->reader->read();
    auto actual = this->reader->getRBFSolverInputJointIndices(index);
    ASSERT_ELEMENTS_EQ(actual, expected, expected.size());
    ASSERT_EQ(1U, this->reader->getRBFSolverCount());
}

TYPED_TEST(RBFReaderWriterTest, SolverInputJointAttributes) {
    const std::uint16_t index = 0U;
    const std::vector<rdf::JointAttributeType> expected{rdf::JointAttributeType::Rotation,
                                                        rdf::JointAttributeType::Translation,
                                                        rdf::JointAttributeType::Rotation};
    this->writer->setRBFSolverInputJointAttributes(index, expected.data(), static_cast<std::uint16_t>(expected.size()));
    this->writer->write();

    this->reader->read();
    auto actual = this->reader->getRBFSolverInputJointAttributes(index);
    ASSERT_ELEMENTS_EQ(actual, expected, expected.size());
    ASSERT_EQ(1U, this->reader->getRBFSolverCount());
}

TYPED_TEST(RBFReaderWriterTest, SolverInputJointAttributeRepresentations) {
    const std::uint16_t index = 0U;
    const std::vector<rdf::JointAttributeRepresentation> expected{rdf::JointAttributeRepresentation::Quaternion,
                                                                  rdf::JointAttributeRepresentation::Vector,
                                                                  rdf::JointAttributeRepresentation::Quaternion};
    this->writer->setRBFSolverInputJointAttributeRepresentations(index,
                                                                 expected.data(),
                                                                 static_cast<std::uint16_t>(expected.size()));
    this->writer->write();

    this->reader->read();
    auto actual = this->reader->getRBFSolverInputJointAttributeRepresentations(index);
    ASSERT_ELEMENTS_EQ(actual, expected, expected.size());
    ASSERT_EQ(1U, this->reader->getRBFSolverCount());
}

TYPED_TEST(RBFReaderWriterTest, SolverOutputPoseIndices) {
    const std::uint16_t index = 0U;
    const std::vector<std::uint16_t> expected{2U, 3U, 4U};
    this->writer->setRBFSolverOutputPoseIndices(index, expected.data(), static_cast<std::uint16_t>(expected.size()));
    this->writer->write();

    this->reader->read();
    auto actual = this->reader->getRBFSolverOutputPoseIndices(index);
    ASSERT_ELEMENTS_EQ(actual, expected, expected.size());
    ASSERT_EQ(1U, this->reader->getRBFSolverCount());
}

TYPED_TEST(RBFReaderWriterTest, ClearSolvers) {
    this->writer->setRBFSolverType(3U, rdf::RBFSolverType::Interpolative);
    this->writer->setRBFSolverType(1U, rdf::RBFSolverType::Interpolative);
    this->writer->clearRBFSolvers();
    this->writer->write();

    this->reader->read();
    ASSERT_EQ(0U, this->reader->getRBFSolverCount());
}

TYPED_TEST(RBFReaderWriterTest, PoseName) {
    const std::uint16_t index = 0U;
    const char* expected = "Pose_1";
    this->writer->setRBFPoseName(index, expected);
    this->writer->write();

    this->reader->read();
    auto actual = this->reader->getRBFPoseName(index);
    ASSERT_STREQ(actual, expected);
    ASSERT_EQ(1U, this->reader->getRBFPoseCount());
}

TYPED_TEST(RBFReaderWriterTest, PoseInputRawControlIndices) {
    const std::uint16_t index = 0U;
    const std::vector<std::uint16_t> expected{1U, 2U, 3U};
    this->writer->setRBFPoseInputRawControlIndices(index, expected.data(), static_cast<std::uint16_t>(expected.size()));
    this->writer->write();

    this->reader->read();
    auto actual = this->reader->getRBFPoseInputRawControlIndices(index);
    ASSERT_ELEMENTS_EQ(actual, expected, expected.size());
    ASSERT_EQ(1U, this->reader->getRBFPoseCount());
}

TYPED_TEST(RBFReaderWriterTest, PoseOutputExpressionIndices) {
    const std::uint16_t index = 0U;
    const std::vector<std::uint16_t> expected{1U, 2U, 3U};
    this->writer->setRBFPoseOutputExpressionIndices(index, expected.data(), static_cast<std::uint16_t>(expected.size()));
    this->writer->write();

    this->reader->read();
    auto actual = this->reader->getRBFPoseOutputExpressionIndices(index);
    ASSERT_ELEMENTS_EQ(actual, expected, expected.size());
    ASSERT_EQ(1U, this->reader->getRBFPoseCount());
}

TYPED_TEST(RBFReaderWriterTest, ClearPoses) {
    this->writer->setRBFPoseName(3U, "Pose_3");
    this->writer->setRBFPoseName(1U, "Pose_1");
    this->writer->clearRBFPoses();
    this->writer->write();

    this->reader->read();
    ASSERT_EQ(0U, this->reader->getRBFPoseCount());
}
