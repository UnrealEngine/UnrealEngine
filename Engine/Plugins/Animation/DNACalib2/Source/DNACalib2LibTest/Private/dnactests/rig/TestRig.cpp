// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "dnactests/Defs.h"
#include "dnactests/types/expressions/readers/ReaderFixtures.h"

#include "dnacalib/DNACalib.h"
#include "dnacalib/TypeDefs.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <numeric>
#include <string>

namespace dnac2 {

namespace {

class RigTest : public ::testing::Test {
protected:
    void SetUp() override {
        sc::StatusProvider provider{};
        provider.reset();
        ASSERT_TRUE(dnac2::Status::isOk());
        rig = dnac2::makeScoped<dnac2::Rig>(&rdfReader, &dnaReader);
        ASSERT_TRUE(dnac2::Status::isOk());
    }

    void TearDown() override {
    }

protected:
    dnac2::DefaultMemoryResource memRes;
    expressionstest::RDFReader rdfReader{&memRes};
    expressionstest::DNAReader dnaReader{&memRes};
    dnac2::ScopedPtr<dnac2::Rig> rig;
};

constexpr std::uint16_t phaseIndex = 0;

}  // namespace

TEST_F(RigTest, RigDefinitionReaderIsNull) {
    auto invalidRig = dnac2::makeScoped<dnac2::Rig>(nullptr, &dnaReader);
    const auto error = dnac2::Status::get();
    ASSERT_EQ(error, dnac2::Rig::RigDefinitionReaderIsNull);
    ASSERT_STREQ(error.message, "Rig definition reader passed to Rig is null.");
}

TEST_F(RigTest, DNAReaderIsNull) {
    auto invalidRig = dnac2::makeScoped<dnac2::Rig>(&rdfReader, static_cast<dnac2::Reader*>(nullptr));
    const auto error = dnac2::Status::get();
    ASSERT_EQ(error, dnac2::Rig::DNAReaderIsNull);
    ASSERT_STREQ(error.message, "DNA reader passed to Rig is null.");
}

namespace {

class MismatchedCoordSysRDFReader : public expressionstest::RDFReader {
public:
    using expressionstest::RDFReader::RDFReader;

    rdf::CoordinateSystem getCoordinateSystem() const override {
        return {rdf::Direction::front, rdf::Direction::right, rdf::Direction::up};
    }
};

class MismatchedRotationSequenceRDFReader : public expressionstest::RDFReader {
public:
    using expressionstest::RDFReader::RDFReader;

    rdf::RotationSequence getRotationSequence() const override {
        return rdf::RotationSequence::zyx;
    }
};

class MismatchedRotationSignRDFReader : public expressionstest::RDFReader {
public:
    using expressionstest::RDFReader::RDFReader;

    rdf::RotationSign getRotationSign() const override {
        return {rdf::RotationDirection::positive, rdf::RotationDirection::negative, rdf::RotationDirection::positive};
    }
};

class MismatchedFaceWindingOrderRDFReader : public expressionstest::RDFReader {
public:
    using expressionstest::RDFReader::RDFReader;

    rdf::FaceWindingOrder getFaceWindingOrder() const override {
        return rdf::FaceWindingOrder::cw;
    }
};

class MismatchedRotationUnitRDFReader : public expressionstest::RDFReader {
public:
    using expressionstest::RDFReader::RDFReader;

    rdf::RotationUnit getRotationUnit() const override {
        return rdf::RotationUnit::radians;
    }
};

class InvalidCoordSysRDFReader : public expressionstest::RDFReader {
public:
    using expressionstest::RDFReader::RDFReader;

    rdf::CoordinateSystem getCoordinateSystem() const override {
        return {rdf::Direction::left, rdf::Direction::up, rdf::Direction::up};
    }
};

class InvalidCoordSysDNAReader : public expressionstest::DNAReader {
public:
    using expressionstest::DNAReader::DNAReader;

    dna::CoordinateSystem getCoordinateSystem() const override {
        return {dna::Direction::left, dna::Direction::up, dna::Direction::up};
    }
};

}  // namespace

TEST_F(RigTest, IncompatibleCoordinateSystem) {
    MismatchedCoordSysRDFReader mismatchedRDFReader{&memRes};
    auto invalidRig = dnac2::makeScoped<dnac2::Rig>(&mismatchedRDFReader, &dnaReader);
    const auto error = dnac2::Status::get();
    ASSERT_EQ(error, dnac2::Rig::IncompatibleRDFAndDNAError);
    ASSERT_STREQ(
        error.message,
        "The coordinate system in RDF (x=front, y=right, z=up) does not match the coordinate system in DNA (x=left, y=up, "
        "z=front). Both must be loaded into the same coordinate system (e.g. through their reader configurations).");
}

TEST_F(RigTest, InvalidCoordinateSystemRDF) {
    InvalidCoordSysRDFReader invalidRDFReader{&memRes};
    auto invalidRig = dnac2::makeScoped<dnac2::Rig>(&invalidRDFReader, &dnaReader);
    const auto error = dnac2::Status::get();
    ASSERT_EQ(error, dnac2::Rig::InvalidRDFCoordinateSystem);
    ASSERT_STREQ(error.message, "The coordinate system in RDF (x=left, y=up, z=up) is not valid.");
}

TEST_F(RigTest, InvalidCoordinateSystemDNA) {
    InvalidCoordSysDNAReader invalidDNAReader{&memRes};
    auto invalidRig = dnac2::makeScoped<dnac2::Rig>(&rdfReader, &invalidDNAReader);
    const auto error = dnac2::Status::get();
    ASSERT_EQ(error, dnac2::Rig::InvalidDNACoordinateSystem);
    ASSERT_STREQ(error.message, "The coordinate system in DNA (x=left, y=up, z=up) is not valid.");
}

TEST_F(RigTest, IncompatibleRotationSequence) {
    MismatchedRotationSequenceRDFReader mismatchedRDFReader{&memRes};
    auto invalidRig = dnac2::makeScoped<dnac2::Rig>(&mismatchedRDFReader, &dnaReader);
    const auto error = dnac2::Status::get();
    ASSERT_EQ(error, dnac2::Rig::IncompatibleRDFAndDNAError);
    ASSERT_STREQ(error.message, "The rotation sequence in RDF (zyx) does not match the rotation sequence in DNA (xyz).");
}

TEST_F(RigTest, IncompatibleRotationSign) {
    MismatchedRotationSignRDFReader mismatchedRDFReader{&memRes};
    auto invalidRig = dnac2::makeScoped<dnac2::Rig>(&mismatchedRDFReader, &dnaReader);
    const auto error = dnac2::Status::get();
    ASSERT_EQ(error, dnac2::Rig::IncompatibleRDFAndDNAError);
    ASSERT_STREQ(error.message,
                 "The rotation sign in RDF (x=positive, y=negative, z=positive) does not match the rotation sign in DNA "
                 "(x=positive, y=positive, z=positive).");
}

TEST_F(RigTest, IncompatibleFaceWindingOrder) {
    MismatchedFaceWindingOrderRDFReader mismatchedRDFReader{&memRes};
    auto invalidRig = dnac2::makeScoped<dnac2::Rig>(&mismatchedRDFReader, &dnaReader);
    const auto error = dnac2::Status::get();
    ASSERT_EQ(error, dnac2::Rig::IncompatibleRDFAndDNAError);
    ASSERT_STREQ(error.message, "The face winding order in RDF (cw) does not match the face winding order in DNA (ccw).");
}

TEST_F(RigTest, IncompatibleRotationUnit) {
    MismatchedRotationUnitRDFReader mismatchedRDFReader{&memRes};
    auto invalidRig = dnac2::makeScoped<dnac2::Rig>(&mismatchedRDFReader, &dnaReader);
    const auto error = dnac2::Status::get();
    ASSERT_EQ(error, dnac2::Rig::IncompatibleRDFAndDNAError);
    ASSERT_STREQ(error.message, "The rotation unit in RDF (radians) does not match the rotation unit in DNA (degrees).");
}

TEST_F(RigTest, InvalidExpression) {
    const std::uint16_t missingExprIndex = 777;
    rig->setJointsAbsolute(missingExprIndex,
                           phaseIndex,
                           dnaReader.getNeutralJointTranslationXs(),
                           dnaReader.getNeutralJointTranslationYs(),
                           dnaReader.getNeutralJointTranslationZs(),
                           dnaReader.getNeutralJointRotationXs(),
                           dnaReader.getNeutralJointRotationYs(),
                           dnaReader.getNeutralJointRotationZs(),
                           dnaReader.getNeutralJointRotationXs(),
                           dnaReader.getNeutralJointRotationYs(),
                           dnaReader.getNeutralJointRotationZs());
    const auto error = dnac2::Status::get();
    ASSERT_EQ(error, dnac2::Rig::InvalidArgumentError);
    ASSERT_STREQ(error.message, "Expression index `777` is out of bounds.");
}

TEST_F(RigTest, ValidExpression) {
    const std::uint16_t expressionIndex = 0;
    rig->setJointsAbsolute(expressionIndex,
                           phaseIndex,
                           dnaReader.getNeutralJointTranslationXs(),
                           dnaReader.getNeutralJointTranslationYs(),
                           dnaReader.getNeutralJointTranslationZs(),
                           dnaReader.getNeutralJointRotationXs(),
                           dnaReader.getNeutralJointRotationYs(),
                           dnaReader.getNeutralJointRotationZs(),
                           dnaReader.getNeutralJointRotationXs(),
                           dnaReader.getNeutralJointRotationYs(),
                           dnaReader.getNeutralJointRotationZs());
    ASSERT_TRUE(dnac2::Status::isOk());
}

TEST_F(RigTest, InvalidJointCountAoS) {
    const std::uint16_t expressionIndex = 0;
    rig->setJointsAbsolute(expressionIndex, phaseIndex, {});
    const auto error = dnac2::Status::get();
    ASSERT_EQ(error, dnac2::Rig::InvalidArgumentError);
    ASSERT_STREQ(error.message, "The passed-in number of joints (0) does not match the expected number of joints (2).");
}

TEST_F(RigTest, InvalidJointCountSoA) {
    const std::uint16_t expressionIndex = 0;
    rig->setJointsAbsolute(expressionIndex, phaseIndex, {}, {}, {}, {}, {}, {}, {}, {}, {});
    const auto error = dnac2::Status::get();
    ASSERT_EQ(error, dnac2::Rig::InvalidArgumentError);
    ASSERT_STREQ(error.message,
                 "The passed-in number of joints (0, 0, 0, 0, 0, 0, 0, 0, 0) does not match the expected number of joints (2).");
}

TEST_F(RigTest, VertexIndicesDeltasCountMismatch) {
    const tdm::fvec3 x{1.0f, 1.0f, 1.0f};
    const std::uint16_t expressionIndex = 0;
    const std::uint16_t meshIndex = 0;
    rig->setCorrectiveBlendShape(expressionIndex, phaseIndex, meshIndex, {}, {&x, 1});
    const auto error = dnac2::Status::get();
    ASSERT_EQ(error, dnac2::Rig::InvalidArgumentError);
    ASSERT_STREQ(error.message, "The passed-in number of vertex indices (0) does not match the passed-in number of deltas (1).");
}

TEST_F(RigTest, DeltaCountGreaterThanMeshVertexCount) {
    const std::array<tdm::fvec3, 6> deltas{tdm::fvec3{1.0f, 1.0f, 1.0f},
                                           tdm::fvec3{1.0f, 1.0f, 1.0f},
                                           tdm::fvec3{1.0f, 1.0f, 1.0f},
                                           tdm::fvec3{1.0f, 1.0f, 1.0f},
                                           tdm::fvec3{1.0f, 1.0f, 1.0f},
                                           tdm::fvec3{1.0f, 1.0f, 1.0f}};
    const std::array<std::uint32_t, 6> indices{0, 1, 2, 3, 4, 5};
    const std::uint16_t expressionIndex = 0;
    const std::uint16_t meshIndex = 0;
    rig->setCorrectiveBlendShape(expressionIndex,
                                 phaseIndex,
                                 meshIndex,
                                 dnac2::ConstArrayView<std::uint32_t>{indices},
                                 dnac2::ConstArrayView<tdm::fvec3>{deltas});
    const auto error = dnac2::Status::get();
    ASSERT_EQ(error, dnac2::Rig::InvalidArgumentError);
    ASSERT_STREQ(error.message,
                 "The passed-in number of vertex indices (6) is greater than the number of vertices in neutral mesh (5).");
}

TEST_F(RigTest, DeltasCountMismatch) {
    const float x = 1.0f;
    const std::uint32_t v = 0;
    const std::uint16_t expressionIndex = 0;
    const std::uint16_t meshIndex = 0;
    rig->setCorrectiveBlendShape(expressionIndex, phaseIndex, meshIndex, {&v, 1}, {&x, 1}, {}, {});
    const auto error = dnac2::Status::get();
    ASSERT_EQ(error, dnac2::Rig::InvalidArgumentError);
    ASSERT_STREQ(error.message,
                 "The passed-in number of vertex indices (1) does not match the passed-in number of deltas (1, 0, 0).");
}

TEST_F(RigTest, JointsOnlyExpression) {
    const float x = 1.0f;
    const std::uint32_t v = 0;
    const std::uint16_t expressionIndex = 2;
    const std::uint16_t meshIndex = 3;
    rig->setCorrectiveBlendShape(expressionIndex, phaseIndex, meshIndex, {&v, 1}, {&x, 1}, {&x, 1}, {&x, 1});
    const auto error = dnac2::Status::get();
    ASSERT_EQ(error, dnac2::Rig::InvalidArgumentError);
    ASSERT_STREQ(error.message, "Expression `expression_3` (2) is joints-only for mesh `mesh_4` (3).");
}

TEST_F(RigTest, SetEmptySculptForJointsOnly) {
    const std::uint16_t expressionIndex = 2;
    const std::uint16_t meshIndex = 3;
    rig->setSculpt(expressionIndex, phaseIndex, meshIndex, {});
    ASSERT_TRUE(dnac2::Status::isOk());

    rig->setSculpt(expressionIndex, phaseIndex, meshIndex, {}, {}, {});
    ASSERT_TRUE(dnac2::Status::isOk());
}

TEST_F(RigTest, InvalidmeshIndex) {
    const std::uint16_t expressionIndex = 0;
    const std::uint16_t meshIndex = 777;
    rig->setSculpt(expressionIndex, phaseIndex, meshIndex, {});
    const auto error = dnac2::Status::get();
    ASSERT_EQ(error, dnac2::Rig::InvalidArgumentError);
    ASSERT_STREQ(error.message, "Mesh index `777` is out of bounds.");
}

TEST_F(RigTest, InvalidVertexCountAoS) {
    const std::uint16_t expressionIndex = 0;
    const std::uint16_t meshIndex = 0;
    rig->setSculpt(expressionIndex, phaseIndex, meshIndex, {});
    const auto error = dnac2::Status::get();
    ASSERT_EQ(error, dnac2::Rig::InvalidArgumentError);
    ASSERT_STREQ(error.message, "The passed-in number of vertices (0) does not match the expected number of vertices (5).");
}

TEST_F(RigTest, InvalidVertexCountSoA) {
    const std::uint16_t expressionIndex = 0;
    const std::uint16_t meshIndex = 0;
    rig->setSculpt(expressionIndex, phaseIndex, meshIndex, {}, {}, {});
    const auto error = dnac2::Status::get();
    ASSERT_EQ(error, dnac2::Rig::InvalidArgumentError);
    ASSERT_STREQ(error.message, "The passed-in number of vertices (0) does not match the expected number of vertices (5).");
}

TEST_F(RigTest, InconsistentVertexCountSoA) {
    const float x = 1.0f;
    std::uint16_t expressionIndex = 0;
    const std::uint16_t meshIndex = 0;
    rig->setSculpt(expressionIndex, phaseIndex, meshIndex, {&x, 1}, {}, {});
    const auto error = dnac2::Status::get();
    ASSERT_EQ(error, dnac2::Rig::InvalidArgumentError);
    ASSERT_STREQ(error.message, "The passed-in number of vertices (1, 0, 0) is inconsistent.");
}

TEST_F(RigTest, SetSculptGetSculpt) {
    const std::array<tdm::fvec3, 5> expected = {tdm::fvec3{5.0f, 0.0f, 12.0f},
                                                tdm::fvec3{14.0f, 9.0f, -7.5f},
                                                tdm::fvec3{26.5f, 0.0f, 25.0f},
                                                tdm::fvec3{0.0f, 8.0f, -1.0f},
                                                tdm::fvec3{3.0f, -5.0f, 5.1f}};
    const std::uint16_t expressionIndex = 0;
    const std::uint16_t meshIndex = 0;
    rig->setSculpt(expressionIndex, phaseIndex, meshIndex, dnac2::ConstArrayView<tdm::fvec3>{expected});
    const auto result = rig->getSculpt(expressionIndex, phaseIndex, meshIndex);
    ASSERT_ELEMENTS_AND_SIZE_EQ(result, expected);
}

TEST_F(RigTest, GetJointsAbsolute) {
    std::uint16_t expressionIndex = 0;
    const auto result = rig->getJointsAbsolute(expressionIndex, phaseIndex);
    const std::array<float, 18> expected =
        {1.0f, 3.0f, 4.0f, 0.0f, 0.0f, 0.0f, 1.0f, 1.0f, 1.0f, 2.5f, 4.5f, 8.0f, 0.0f, 0.0f, 0.0f, 1.0f, 1.0f, 1.0f};
    ASSERT_ELEMENTS_EQ(result, expected, expected.size());
}

TEST_F(RigTest, GetJointsDelta) {
    std::uint16_t expressionIndex = 0;
    auto result = rig->getJointsDelta(expressionIndex, phaseIndex);
    std::array<float, 18> expected = {0.0f};
    ASSERT_ELEMENTS_NEAR(result, expected, expected.size(), 0.0001f);

    expressionIndex = 1;
    result = rig->getJointsDelta(expressionIndex, phaseIndex);
    expected = {1.0f, 7.0f, 0.0f, 13.0f, 4.0f, 10.0f, 1.0f, 0.0f, 7.0f, 0.0f, 0.0f, 13.0f, 0.0f, 4.0f, 7.0f, 4.0f, 0.0f, 0.0f};
    ASSERT_ELEMENTS_NEAR(result, expected, expected.size(), 0.0001f);
}

TEST_F(RigTest, SetJointsAbsoluteGetJointsAbsolute) {
    const std::array<float, 18> absJoints{0.5f,
                                          0.5f,
                                          0.5f,
                                          10.0f,
                                          20.0f,
                                          30.0f,
                                          0.8f,
                                          0.8f,
                                          0.8f,
                                          -0.5f,
                                          -0.5f,
                                          -0.5f,
                                          -10.0f,
                                          -20.0f,
                                          -30.0f,
                                          -0.8f,
                                          -0.8f,
                                          -0.8f};
    const std::uint16_t expressionIndex = 0;
    rig->setJointsAbsolute(expressionIndex, phaseIndex, dnac2::ConstArrayView<float>{absJoints});
    const auto result = rig->getJointsAbsolute(expressionIndex, phaseIndex);
    ASSERT_ELEMENTS_NEAR(result, absJoints, absJoints.size(), 0.0001f);
}

TEST_F(RigTest, SetJointsAbsoluteGetJointsDelta) {
    const std::array<float, 18> absJoints{0.5f,
                                          0.5f,
                                          0.5f,
                                          10.0f,
                                          20.0f,
                                          30.0f,
                                          0.8f,
                                          0.8f,
                                          0.8f,
                                          -0.5f,
                                          -0.5f,
                                          -0.5f,
                                          -10.0f,
                                          -20.0f,
                                          -30.0f,
                                          -0.8f,
                                          -0.8f,
                                          -0.8f};
    const std::uint16_t expressionIndex = 0;
    rig->setJointsAbsolute(expressionIndex, phaseIndex, dnac2::ConstArrayView<float>{absJoints});
    const auto result = rig->getJointsDelta(expressionIndex, phaseIndex);
    const std::array<float, 18> expected = {-0.5f,
                                            -2.5f,
                                            -3.5f,
                                            10.0f,
                                            20.0,
                                            30.0f,
                                            -0.2f,
                                            -0.2f,
                                            -0.2f,
                                            -3.0f,
                                            -5.0f,
                                            -8.5f,
                                            -10.0f,
                                            -20.0f,
                                            -30.0f,
                                            -1.8f,
                                            -1.8f,
                                            -1.8f};
    ASSERT_ELEMENTS_NEAR(result, expected, absJoints.size(), 0.0001f);
}

TEST_F(RigTest, SetJointsDeltaGetJointsDelta) {
    const std::array<float, 18> deltaJoints{0.5f,
                                            0.5f,
                                            0.5f,
                                            10.0f,
                                            20.0f,
                                            30.0f,
                                            0.8f,
                                            0.8f,
                                            0.8f,
                                            -0.5f,
                                            -0.5f,
                                            -0.5f,
                                            -10.0f,
                                            -20.0f,
                                            -30.0f,
                                            -0.8f,
                                            -0.8f,
                                            -0.8f};
    const std::uint16_t expressionIndex = 0;
    rig->setJointsDelta(expressionIndex, phaseIndex, dnac2::ConstArrayView<float>{deltaJoints});
    const auto result = rig->getJointsDelta(expressionIndex, phaseIndex);
    ASSERT_ELEMENTS_NEAR(result, deltaJoints, deltaJoints.size(), 0.0001f);
}

TEST_F(RigTest, SetJointsDeltaGetJointsAbsolute) {
    const std::array<float, 18> deltaJoints{0.5f,
                                            0.5f,
                                            0.5f,
                                            10.0f,
                                            20.0f,
                                            30.0f,
                                            0.8f,
                                            0.8f,
                                            0.8f,
                                            -0.5f,
                                            -0.5f,
                                            -0.5f,
                                            -10.0f,
                                            -20.0f,
                                            -30.0f,
                                            -0.8f,
                                            -0.8f,
                                            -0.8f};
    const std::uint16_t expressionIndex = 0;
    rig->setJointsDelta(expressionIndex, phaseIndex, dnac2::ConstArrayView<float>{deltaJoints});
    const auto result = rig->getJointsAbsolute(expressionIndex, phaseIndex);
    const std::array<float, 18> expected =
        {1.5f, 3.5f, 4.5f, 10.0f, 20.0f, 30.0f, 1.8f, 1.8f, 1.8f, 2.0f, 4.0f, 7.5f, -10.0f, -20.0f, -30.0f, 0.2f, 0.2f, 0.2f};
    ASSERT_ELEMENTS_NEAR(result, expected, deltaJoints.size(), 0.0001f);
}

TEST_F(RigTest, GetJointAbsolute) {
    const std::uint16_t expressionIndex = 0;
    const std::uint16_t jointIndex = 1;
    const auto result = rig->getJointAbsolute(expressionIndex, phaseIndex, jointIndex);
    const std::array<float, 9> expected = {2.5f, 4.5f, 8.0f, 0.0f, 0.0f, 0.0f, 1.0f, 1.0f, 1.0f};
    ASSERT_ELEMENTS_EQ(result, expected, expected.size());
}

TEST_F(RigTest, GetJointDelta) {
    std::uint16_t expressionIndex = 0;
    const std::uint16_t jointIndex = 1;
    auto result = rig->getJointDelta(expressionIndex, phaseIndex, jointIndex);
    std::array<float, 9> expected = {0.0f};
    ASSERT_ELEMENTS_NEAR(result, expected, expected.size(), 0.0001f);

    expressionIndex = 1;
    expected = {0.0f, 0.0f, 13.0f, 0.0f, 4.0f, 7.0f, 4.0f, 0.0f, 0.0f};
    result = rig->getJointDelta(expressionIndex, phaseIndex, jointIndex);
    ASSERT_ELEMENTS_NEAR(result, expected, expected.size(), 0.0001f);
}

TEST_F(RigTest, SetJoint) {
    const std::array<float, 9> absJoint{-0.5f, -0.5f, -0.5f, -10.0f, -20.0f, -30.0f, -0.8f, -0.8f, -0.8f};
    const std::uint16_t expressionIndex = 0;
    const std::uint16_t jointIndex = 1;
    rig->setJointAbsolute(expressionIndex, phaseIndex, jointIndex, dnac2::ConstArrayView<float>{absJoint});
    const auto result = rig->getJointAbsolute(expressionIndex, phaseIndex, jointIndex);
    ASSERT_ELEMENTS_NEAR(result, absJoint, absJoint.size(), 0.0001f);
}

TEST_F(RigTest, GetCorrectiveBlendShapeVertexIndices) {
    const std::uint16_t expressionIndex = 0;
    const std::uint16_t meshIndex = 0;
    const auto result = rig->getCorrectiveBlendShapeVertexIndices(expressionIndex, phaseIndex, meshIndex);
    const std::array<std::uint32_t, 5> expected = {0, 1, 2, 3, 4};
    ASSERT_ELEMENTS_AND_SIZE_EQ(result, expected);
    ASSERT_TRUE(dnac2::Status::isOk());
}

TEST_F(RigTest, GetCorrectiveBlendShapeDeltas) {
    const std::uint16_t expressionIndex = 0;
    const std::uint16_t meshIndex = 0;
    const auto result = rig->getCorrectiveBlendShapeDeltas(expressionIndex, phaseIndex, meshIndex);
    const std::array<tdm::fvec3, 5> expected = {tdm::fvec3{1.0f, -1.0f, 1.0f},
                                                tdm::fvec3{2.0f, 7.0f, -2.0f},
                                                tdm::fvec3{3.0f, -3.0f, 3.0f},
                                                tdm::fvec3{4.0f, 4.0f, -4.0f},
                                                tdm::fvec3{1.0f, -10.0f, -1.0f}};
    ASSERT_ELEMENTS_AND_SIZE_EQ(result, expected);
    ASSERT_TRUE(dnac2::Status::isOk());
}

TEST_F(RigTest, SetCorrectiveBlendShape) {
    const std::array<tdm::fvec3, 3> deltas{tdm::fvec3{1.0f, 2.0f, 3.0f},
                                           tdm::fvec3{4.0f, 5.0f, 6.0f},
                                           tdm::fvec3{7.0f, 8.0f, 9.0f}};
    const std::array<std::uint32_t, 3> vertexIndices{0, 2, 4};
    const std::uint16_t expressionIndex = 1;
    const std::uint16_t meshIndex = 0;
    rig->setCorrectiveBlendShape(expressionIndex,
                                 phaseIndex,
                                 meshIndex,
                                 dnac2::ConstArrayView<std::uint32_t>{vertexIndices},
                                 dnac2::ConstArrayView<tdm::fvec3>{deltas});
    const auto resultVertexIndices = rig->getCorrectiveBlendShapeVertexIndices(expressionIndex, phaseIndex, meshIndex);
    ASSERT_ELEMENTS_AND_SIZE_EQ(resultVertexIndices, vertexIndices);
    const auto resultDeltas = rig->getCorrectiveBlendShapeDeltas(expressionIndex, phaseIndex, meshIndex);
    ASSERT_ELEMENTS_NEAR(resultDeltas[0], deltas[0], 3, 0.0001f);
    ASSERT_ELEMENTS_NEAR(resultDeltas[1], deltas[1], 3, 0.0001f);
    ASSERT_ELEMENTS_NEAR(resultDeltas[2], deltas[2], 3, 0.0001f);
    ASSERT_TRUE(dnac2::Status::isOk());
}

TEST_F(RigTest, SetCorrectiveBlendShapeSeparateDeltas) {
    const std::array<tdm::fvec3, 3> expectedDeltas{tdm::fvec3{1.0f, 2.0f, 3.0f},
                                                   tdm::fvec3{4.0f, 5.0f, 6.0f},
                                                   tdm::fvec3{7.0f, 8.0f, 9.0f}};
    const std::array<float, 3> deltaXs{1.0f, 4.0f, 7.0f};
    const std::array<float, 3> deltaYs{2.0f, 5.0f, 8.0f};
    const std::array<float, 3> deltaZs{3.0f, 6.0f, 9.0f};
    const std::array<std::uint32_t, 3> vertexIndices{0, 2, 4};
    const std::uint16_t expressionIndex = 1;
    const std::uint16_t meshIndex = 0;
    rig->setCorrectiveBlendShape(expressionIndex,
                                 phaseIndex,
                                 meshIndex,
                                 dnac2::ConstArrayView<std::uint32_t>{vertexIndices},
                                 dnac2::ConstArrayView<float>{deltaXs},
                                 dnac2::ConstArrayView<float>{deltaYs},
                                 dnac2::ConstArrayView<float>{deltaZs});
    const auto resultVertexIndices = rig->getCorrectiveBlendShapeVertexIndices(expressionIndex, phaseIndex, meshIndex);
    ASSERT_ELEMENTS_AND_SIZE_EQ(resultVertexIndices, vertexIndices);
    const auto resultDeltas = rig->getCorrectiveBlendShapeDeltas(expressionIndex, phaseIndex, meshIndex);
    ASSERT_ELEMENTS_NEAR(resultDeltas[0], expectedDeltas[0], 3, 0.0001f);
    ASSERT_ELEMENTS_NEAR(resultDeltas[1], expectedDeltas[1], 3, 0.0001f);
    ASSERT_ELEMENTS_NEAR(resultDeltas[2], expectedDeltas[2], 3, 0.0001f);
    ASSERT_TRUE(dnac2::Status::isOk());
}

TEST_F(RigTest, GetNeutralJoints) {
    const auto result = rig->getNeutralJoints();
    const std::array<float, 18> expected =
        {1.0f, 3.0f, 4.0f, 1.0f, 3.0f, 4.0f, 1.0f, 1.0f, 1.0f, 2.5f, 4.5f, 8.0f, 2.5f, 4.5f, 8.0f, 1.0f, 1.0f, 1.0f};
    ASSERT_ELEMENTS_NEAR(result, expected, expected.size(), 0.0001f);
}

TEST_F(RigTest, SetNeutralJoints) {
    const std::array<float, 18> joints{0.5f,
                                       0.5f,
                                       0.5f,
                                       10.0f,
                                       20.0f,
                                       30.0f,
                                       0.8f,
                                       0.8f,
                                       0.8f,
                                       -0.5f,
                                       -0.5f,
                                       -0.5f,
                                       -10.0f,
                                       -20.0f,
                                       -30.0f,
                                       -0.8f,
                                       -0.8f,
                                       -0.8f};
    rig->setNeutralJoints(dnac2::ConstArrayView<float>{joints});
    const auto result = rig->getNeutralJoints();
    ASSERT_ELEMENTS_NEAR(result, joints, joints.size(), 0.0001f);
}

TEST_F(RigTest, SetNeutralJointsGetJoints) {
    const std::array<float, 18> joints{0.5f,
                                       0.5f,
                                       0.5f,
                                       10.0f,
                                       20.0f,
                                       30.0f,
                                       0.8f,
                                       0.8f,
                                       0.8f,
                                       -0.5f,
                                       -0.5f,
                                       -0.5f,
                                       -10.0f,
                                       -20.0f,
                                       -30.0f,
                                       -0.8f,
                                       -0.8f,
                                       -0.8f};
    rig->setNeutralJoints(dnac2::ConstArrayView<float>{joints});
    const std::array<float, 9> expected = {-0.5f, -0.5f, -0.5f, 0.0f, 0.0f, 0.0f, -0.8f, -0.8f, -0.8f};
    const std::uint16_t expressionIndex = 0;
    const std::uint16_t jointIndex = 1;
    const auto result = rig->getJointAbsolute(expressionIndex, phaseIndex, jointIndex);
    ASSERT_ELEMENTS_NEAR(result, expected, expected.size(), 0.0001f);
}

TEST_F(RigTest, GetNeutralJoint) {
    const std::uint16_t jointIndex = 1;
    const auto result = rig->getNeutralJoint(jointIndex);
    const std::array<float, 9> expected = {2.5f, 4.5f, 8.0f, 2.5f, 4.5f, 8.0f, 1.0f, 1.0f, 1.0f};
    ASSERT_ELEMENTS_NEAR(result, expected, expected.size(), 0.0001f);
}

TEST_F(RigTest, SetNeutralJoint) {
    const std::uint16_t jointIndex = 1;
    const std::array<float, 9> joint{-0.5f, -0.5f, -0.5f, -10.0f, -20.0f, -30.0f, -0.8f, -0.8f, -0.8f};
    rig->setNeutralJoint(jointIndex, dnac2::ConstArrayView<float>{joint});
    const auto result = rig->getNeutralJoint(jointIndex);
    ASSERT_ELEMENTS_NEAR(result, joint, joint.size(), 0.0001f);
}

TEST_F(RigTest, GetVertexCount) {
    const std::uint16_t meshIndex = 3;
    const auto vertexCount = rig->getVertexCount(meshIndex);
    ASSERT_EQ(vertexCount, dnaReader.getVertexPositionCount(3));
}

TEST_F(RigTest, GetNeutralMesh) {
    const std::uint16_t meshIndex = 3;
    const auto result = rig->getNeutralMesh(meshIndex);
    const std::array<tdm::fvec3, 2> expected = {tdm::fvec3{-4.0f, 4.0f, 3.0f}, tdm::fvec3{2.0f, 5.0f, 6.1f}};
    ASSERT_ELEMENTS_EQ(result, expected, expected.size());
}

TEST_F(RigTest, SetNeutralMeshAoS) {
    const std::uint16_t meshIndex = 3;
    const std::array<tdm::fvec3, 2> expected = {tdm::fvec3{-1.0f, -2.0f, -3.0f}, tdm::fvec3{7.0f, 8.0f, 9.0f}};
    rig->setNeutralMesh(meshIndex, dnac2::ConstArrayView<tdm::fvec3>{expected});
    const auto result = rig->getNeutralMesh(meshIndex);
    ASSERT_ELEMENTS_EQ(result, expected, expected.size());
}

TEST_F(RigTest, SetNeutralMeshAoSInvalidVertexCount) {
    const std::array<tdm::fvec3, 1> expected = {tdm::fvec3{-1.0f, -2.0f, -3.0f}};
    const std::uint16_t meshIndex = 3;
    rig->setNeutralMesh(meshIndex, dnac2::ConstArrayView<tdm::fvec3>{expected});
    const auto error = dnac2::Status::get();
    ASSERT_EQ(error, dnac2::Rig::InvalidArgumentError);
    ASSERT_STREQ(error.message, "The passed-in number of vertices (1) does not match the expected number of vertices (2).");
}

TEST_F(RigTest, SetNeutralMeshSoA) {
    const std::array<float, 2> xs = {-1.0f, 7.0f};
    const std::array<float, 2> ys = {-2.0f, 8.0f};
    const std::array<float, 2> zs = {-3.0f, 9.0f};
    const std::array<tdm::fvec3, 2> expected = {tdm::fvec3{-1.0f, -2.0f, -3.0f}, tdm::fvec3{7.0f, 8.0f, 9.0f}};
    const std::uint16_t meshIndex = 3;
    rig->setNeutralMesh(meshIndex,
                        dnac2::ConstArrayView<float>{xs},
                        dnac2::ConstArrayView<float>{ys},
                        dnac2::ConstArrayView<float>{zs});
    const auto result = rig->getNeutralMesh(meshIndex);
    ASSERT_ELEMENTS_EQ(result, expected, expected.size());
}

TEST_F(RigTest, SetNeutralMeshSoAInconsistentVertexCount) {
    const std::array<float, 2> xs = {-1.0f, 7.0f};
    const std::array<float, 2> ys = {-2.0f, 8.0f};
    const std::array<float, 3> zs = {-3.0f, 9.0f, 0.0f};
    const std::uint16_t meshIndex = 3;
    rig->setNeutralMesh(meshIndex,
                        dnac2::ConstArrayView<float>{xs},
                        dnac2::ConstArrayView<float>{ys},
                        dnac2::ConstArrayView<float>{zs});
    const auto error = dnac2::Status::get();
    ASSERT_EQ(error, dnac2::Rig::InvalidArgumentError);
    ASSERT_STREQ(error.message, "The passed-in number of vertices (2, 2, 3) is inconsistent.");
}

TEST_F(RigTest, SetNeutralMeshSoAInvalidVertexCount) {
    const std::array<float, 1> xs = {1.0f};
    const std::array<float, 1> ys = {-2.0f};
    const std::array<float, 1> zs = {-3.0f};
    const std::uint16_t meshIndex = 3;
    rig->setNeutralMesh(meshIndex,
                        dnac2::ConstArrayView<float>{xs},
                        dnac2::ConstArrayView<float>{ys},
                        dnac2::ConstArrayView<float>{zs});
    const auto error = dnac2::Status::get();
    ASSERT_EQ(error, dnac2::Rig::InvalidArgumentError);
    ASSERT_STREQ(error.message, "The passed-in number of vertices (1) does not match the expected number of vertices (2).");
}

TEST_F(RigTest, SetNeutralMeshCopyOtherNeutralMeshes) {
    const std::array<float, 2> xs = {-1.0f, 7.0f};
    const std::array<float, 2> ys = {-2.0f, 8.0f};
    const std::array<float, 2> zs = {-3.0f, 9.0f};
    const std::array<tdm::fvec3, 2> expected = {tdm::fvec3{-1.0f, -2.0f, -3.0f}, tdm::fvec3{7.0f, 8.0f, 9.0f}};
    const std::uint16_t meshIndex0 = 0;
    const std::uint16_t meshIndex1 = 1;
    const std::uint16_t meshIndex2 = 2;
    const std::uint16_t meshIndex3 = 3;
    const auto neutralMesh1 = rig->getNeutralMesh(meshIndex0);
    const auto neutralMesh2 = rig->getNeutralMesh(meshIndex1);
    const auto neutralMesh3 = rig->getNeutralMesh(meshIndex2);

    rig->setNeutralMesh(meshIndex3,
                        dnac2::ConstArrayView<float>{xs},
                        dnac2::ConstArrayView<float>{ys},
                        dnac2::ConstArrayView<float>{zs});

    // Check that other neutral meshes are same as before (as in the previous version)
    const auto newNeutralMesh1 = rig->getNeutralMesh(meshIndex0);
    const auto newNeutralMesh2 = rig->getNeutralMesh(meshIndex1);
    const auto newNeutralMesh3 = rig->getNeutralMesh(meshIndex2);
    const auto newNeutralMesh4 = rig->getNeutralMesh(meshIndex3);
    ASSERT_ELEMENTS_AND_SIZE_EQ(newNeutralMesh1, neutralMesh1);
    ASSERT_ELEMENTS_AND_SIZE_EQ(newNeutralMesh2, neutralMesh2);
    ASSERT_ELEMENTS_AND_SIZE_EQ(newNeutralMesh3, neutralMesh3);
    ASSERT_ELEMENTS_AND_SIZE_EQ(newNeutralMesh4, expected);
}

TEST_F(RigTest, GetSkinWeightValues) {
    const std::uint16_t meshIndex = 0;
    const std::array<float, 2> expectedWeights{0.5f, 0.5f};
    const auto resultSkinWeights = rig->getSkinWeightValues(meshIndex, 0u);
    ASSERT_ELEMENTS_AND_SIZE_EQ(resultSkinWeights, expectedWeights);
}

TEST_F(RigTest, GetSkinWeightValuesIncorectVertexIndex) {
    const std::uint16_t meshIndex = 0;
    rig->getSkinWeightValues(meshIndex, 14u);
    const auto error = dnac2::Status::get();
    ASSERT_EQ(error, dnac2::Rig::InvalidArgumentError);
    ASSERT_STREQ(error.message, "The passed-in vertexIndex (14) is out of bounds. Mesh `mesh_1` (0) has 5 vertices.");
}

TEST_F(RigTest, SetSkinWeightValues) {
    const std::array<float, 1> expectedSkinWeights{1.0f};
    const std::uint16_t meshIndex = 0;
    rig->setSkinWeightValues(meshIndex, 0u, dnac2::ConstArrayView<float>{expectedSkinWeights});
    ASSERT_TRUE(dnac2::Status::isOk());
    const auto resultSkinWeights = rig->getSkinWeightValues(meshIndex, 0u);
    ASSERT_ELEMENTS_AND_SIZE_EQ(resultSkinWeights, expectedSkinWeights);
}

TEST_F(RigTest, SetNegativeSkinWeightValues) {
    std::array<float, 1> expectedSkinWeights{-1e-10f};
    const std::uint16_t meshIndex = 0;
    rig->setSkinWeightValues(meshIndex, 0u, dnac2::ConstArrayView<float>{expectedSkinWeights});
    ASSERT_TRUE(dnac2::Status::isOk());
    expectedSkinWeights[0] = -0.4f;
    rig->setSkinWeightValues(meshIndex, 0u, dnac2::ConstArrayView<float>{expectedSkinWeights});
    const auto error = dnac2::Status::get();
    ASSERT_EQ(error, dnac2::Rig::NegativeSkinWeightValuesError);
    ASSERT_STREQ(error.message, "The passed-in skin weight values contain negative value (-0.400000).");
}

TEST_F(RigTest, SetSkinWeightValuesGreaterThanMaximumInfluencePerVertex) {
    const std::array<float, 5> expectedSkinWeights{0.1f, 0.2f, 0.3f, 0.1f, 0.3f};
    const std::uint16_t meshIndex = 0;
    rig->setSkinWeightValues(meshIndex, 0u, dnac2::ConstArrayView<float>{expectedSkinWeights});
    const auto error = dnac2::Status::get();
    ASSERT_EQ(error, dnac2::Rig::MaximumInfluencePerVertexError);
    ASSERT_STREQ(error.message,
                 "The passed-in non-zero skin weight value count (5) surpasses maximum allowed influence per vertex (4).");
}

TEST_F(RigTest, SetSkinWeightValuesNonZeroLessThanMaximumInfluencePerVertex) {
    const std::array<float, 5> expectedSkinWeights{0.1f, 0.2f, 0.3f, 0.0f, 0.0f};
    const std::uint16_t meshIndex = 0;
    rig->setSkinWeightValues(meshIndex, 0u, dnac2::ConstArrayView<float>{expectedSkinWeights});
    ASSERT_TRUE(dnac2::Status::isOk());
}

TEST_F(RigTest, SetSkinWeightValuesNonZeroGreaterThanMaximumInfluencePerVertex) {
    const std::array<float, 7> expectedSkinWeights{0.1f, 0.2f, 0.3f, 0.0f, 0.0f, 0.4f, 0.2f};
    const std::uint16_t meshIndex = 0;
    rig->setSkinWeightValues(meshIndex, 0u, dnac2::ConstArrayView<float>{expectedSkinWeights});
    const auto error = dnac2::Status::get();
    ASSERT_EQ(error, dnac2::Rig::MaximumInfluencePerVertexError);
    ASSERT_STREQ(error.message,
                 "The passed-in non-zero skin weight value count (5) surpasses maximum allowed influence per vertex (4).");
}

TEST_F(RigTest, SetSkinWeightValuesIncorrectVertexIndex) {
    const std::array<float, 2> expectedWeights{0.5f, 0.5f};
    const std::uint16_t meshIndex = 0;
    rig->setSkinWeightValues(meshIndex, 14u, dnac2::ConstArrayView<float>{expectedWeights});
    const auto error = dnac2::Status::get();
    ASSERT_EQ(error, dnac2::Rig::InvalidArgumentError);
    ASSERT_STREQ(error.message, "The passed-in vertexIndex (14) is out of bounds. Mesh `mesh_1` (0) has 5 vertices.");
}

TEST_F(RigTest, GetSkinWeightJointIndices) {
    const std::array<std::uint16_t, 2> expectedJointIndices{0u, 1u};
    const std::uint16_t meshIndex = 0;
    const auto resultJointIndices = rig->getSkinWeightJointIndices(meshIndex, 0u);
    ASSERT_ELEMENTS_AND_SIZE_EQ(resultJointIndices, expectedJointIndices);
}

TEST_F(RigTest, GetSkinWeightJointIndicesIncorrectVertexIndex) {
    const std::uint16_t meshIndex = 0;
    rig->getSkinWeightJointIndices(meshIndex, 14u);
    const auto error = dnac2::Status::get();
    ASSERT_EQ(error, dnac2::Rig::InvalidArgumentError);
    ASSERT_STREQ(error.message, "The passed-in vertexIndex (14) is out of bounds. Mesh `mesh_1` (0) has 5 vertices.");
}

TEST_F(RigTest, SetSkinWeightJointIndices) {
    const std::array<std::uint16_t, 1> expectedJointIndices{1u};
    const std::uint16_t meshIndex = 0;
    rig->setSkinWeightJointIndices(meshIndex, 0u, dnac2::ConstArrayView<std::uint16_t>{expectedJointIndices});
    ASSERT_TRUE(dnac2::Status::isOk());
    const auto resultSkinWeightJointIndices = rig->getSkinWeightJointIndices(meshIndex, 0u);
    ASSERT_ELEMENTS_AND_SIZE_EQ(resultSkinWeightJointIndices, expectedJointIndices);
}

TEST_F(RigTest, SetSkinWeightJointIndicesIncorrectVertexIndex) {
    const std::array<std::uint16_t, 2> expectedJointIndices{0u, 1u};
    const std::uint16_t meshIndex = 0;
    rig->setSkinWeightJointIndices(meshIndex, 13u, dnac2::ConstArrayView<std::uint16_t>{expectedJointIndices});
    const auto error = dnac2::Status::get();
    ASSERT_EQ(error, dnac2::Rig::InvalidArgumentError);
    ASSERT_STREQ(error.message, "The passed-in vertexIndex (13) is out of bounds. Mesh `mesh_1` (0) has 5 vertices.");
}

TEST_F(RigTest, SetSkinWeightsCopyOtherSkinWeights) {
    const std::array<float, 1> expectedSkinWeightValues{1.0f};
    const std::array<std::uint16_t, 1> expectedSkinWeightJointIndices{0u};

    const std::uint16_t meshIndex0 = 0;
    const std::uint16_t meshIndex1 = 1;
    const std::uint16_t meshIndex2 = 2;
    const std::uint16_t meshIndex3 = 3;

    const auto skinWeightJointIndices2 = rig->getSkinWeightJointIndices(meshIndex1, 0u);
    const auto skinWeightJointIndices3 = rig->getSkinWeightJointIndices(meshIndex2, 0u);
    const auto skinWeightJointIndices4 = rig->getSkinWeightJointIndices(meshIndex3, 0u);

    const auto skinWeightValues2 = rig->getSkinWeightValues(meshIndex1, 0u);
    const auto skinWeightValues3 = rig->getSkinWeightValues(meshIndex2, 0u);
    const auto skinWeightValues4 = rig->getSkinWeightValues(meshIndex3, 0u);
    rig->setSkinWeightValues(meshIndex0, 0u, dnac2::ConstArrayView<float>{expectedSkinWeightValues});
    rig->setSkinWeightJointIndices(meshIndex0, 0u, dnac2::ConstArrayView<std::uint16_t>{expectedSkinWeightJointIndices});
    ASSERT_TRUE(dnac2::Status::isOk());

    // Check that other skin weights are same as before (as in the previous version)
    const auto newSkinWeightJointIndices1 = rig->getSkinWeightJointIndices(meshIndex0, 0u);
    const auto newSkinWeightJointIndices2 = rig->getSkinWeightJointIndices(meshIndex1, 0u);
    const auto newSkinWeightJointIndices3 = rig->getSkinWeightJointIndices(meshIndex2, 0u);
    const auto newSkinWeightJointIndices4 = rig->getSkinWeightJointIndices(meshIndex3, 0u);
    const auto newSkinWeightValues1 = rig->getSkinWeightValues(meshIndex0, 0u);
    const auto newSkinWeightValues2 = rig->getSkinWeightValues(meshIndex1, 0u);
    const auto newSkinWeightValues3 = rig->getSkinWeightValues(meshIndex2, 0u);
    const auto newSkinWeightValues4 = rig->getSkinWeightValues(meshIndex3, 0u);
    ASSERT_ELEMENTS_AND_SIZE_EQ(newSkinWeightJointIndices1, expectedSkinWeightJointIndices);
    ASSERT_ELEMENTS_AND_SIZE_EQ(newSkinWeightJointIndices2, skinWeightJointIndices2);
    ASSERT_ELEMENTS_AND_SIZE_EQ(newSkinWeightJointIndices3, skinWeightJointIndices3);
    ASSERT_ELEMENTS_AND_SIZE_EQ(newSkinWeightJointIndices4, skinWeightJointIndices4);
    ASSERT_ELEMENTS_AND_SIZE_EQ(newSkinWeightValues1, expectedSkinWeightValues);
    ASSERT_ELEMENTS_AND_SIZE_EQ(newSkinWeightValues2, skinWeightValues2);
    ASSERT_ELEMENTS_AND_SIZE_EQ(newSkinWeightValues3, skinWeightValues3);
    ASSERT_ELEMENTS_AND_SIZE_EQ(newSkinWeightValues4, skinWeightValues4);
}

TEST_F(RigTest, GetDirtyExpressionIndices) {
    const std::array<float, 9> absJoint{-0.5f, -0.5f, -0.5f, -10.0f, -20.0f, -30.0f, -0.8f, -0.8f, -0.8f};
    const std::uint16_t expressionIndex0 = 0;
    const std::uint16_t expressionIndex1 = 1;
    const std::uint16_t jointIndex = 1;
    ASSERT_EQ(rig->getDirtyExpressionIndices(), dnac2::ConstArrayView<std::uint16_t>{});

    const std::uint16_t expected[] = {0u, 1u};

    rig->setJointAbsolute(expressionIndex0, phaseIndex, jointIndex, dnac2::ConstArrayView<float>{absJoint});
    ASSERT_EQ(rig->getDirtyExpressionIndices(), (dnac2::ConstArrayView<std::uint16_t>{expected, 1ul}));

    rig->setJointAbsolute(expressionIndex1, phaseIndex, jointIndex, dnac2::ConstArrayView<float>{absJoint});
    ASSERT_EQ(rig->getDirtyExpressionIndices(), (dnac2::ConstArrayView<std::uint16_t>{expected, 2ul}));
}

TEST_F(RigTest, SetDirtyExpressionIndices) {
    ASSERT_EQ(rig->getDirtyExpressionIndices(), dnac2::ConstArrayView<std::uint16_t>{});

    const std::uint16_t expected[] = {0u, 1u};
    rig->setDirtyExpressionIndices(dnac2::ConstArrayView<std::uint16_t>{expected, 2ul});
    ASSERT_EQ(rig->getDirtyExpressionIndices(), (dnac2::ConstArrayView<std::uint16_t>{expected, 2ul}));
}

TEST_F(RigTest, ClearDirtyExpressionIndices) {
    const std::uint16_t expected[] = {0u, 1u};
    rig->setDirtyExpressionIndices(dnac2::ConstArrayView<std::uint16_t>{expected, 2ul});
    ASSERT_EQ(rig->getDirtyExpressionIndices(), (dnac2::ConstArrayView<std::uint16_t>{expected, 2ul}));
    rig->clearDirtyExpressionIndices(dnac2::ConstArrayView<std::uint16_t>{expected, 1ul});
    ASSERT_EQ(rig->getDirtyExpressionIndices(), (dnac2::ConstArrayView<std::uint16_t>{expected + 1ul, 1ul}));
}

TEST_F(RigTest, CalculateDeltaJoints) {
    const std::array<float, 9> currentJoint1{4.0f, 4.0f, 4.0f, 5.0f, 5.0f, 5.0f, 6.0f, 6.0f, 6.0f};
    const std::array<float, 9> prevJoint1{3.0f, 3.0f, 3.0f, 2.0f, 2.0f, 2.0f, 1.0f, 1.0f, 1.0f};
    const std::array<float, 9> deltaJoint1{1.0f, 1.0f, 1.0f, 3.0f, 3.0f, 3.0f, 5.0f, 5.0f, 5.0f};

    const std::array<float, 9> currentJoint2{3.0f, 3.0f, 3.0f, 2.0f, 2.0f, 2.0f, 1.0f, 1.0f, 1.0f};
    const std::array<float, 9> prevJoint2{4.0f, 4.0f, 4.0f, 5.0f, 5.0f, 5.0f, 6.0f, 6.0f, 6.0f};
    const std::array<float, 9> deltaJoint2{-1.0f, -1.0f, -1.0f, -3.0f, -3.0f, -3.0f, -5.0f, -5.0f, -5.0f};

    const std::uint16_t expressionIndex = 0;
    const std::uint16_t jointIndex0 = 0;
    const std::uint16_t jointIndex1 = 1;

    auto prevRig = dnac2::makeScoped<dnac2::Rig>(&rdfReader, &dnaReader);
    auto currentRig = dnac2::makeScoped<dnac2::Rig>(&rdfReader, &dnaReader);
    dnac2::RigDelta deltaRig{dnac2::ConstArrayView<std::uint16_t>{&expressionIndex, 1u}, &rdfReader, &memRes};

    currentRig->setJointAbsolute(expressionIndex, phaseIndex, jointIndex0, dnac2::ConstArrayView<float>{currentJoint1});
    currentRig->setJointAbsolute(expressionIndex, phaseIndex, jointIndex1, dnac2::ConstArrayView<float>{currentJoint2});
    prevRig->setJointAbsolute(expressionIndex, phaseIndex, jointIndex0, dnac2::ConstArrayView<float>{prevJoint1});
    prevRig->setJointAbsolute(expressionIndex, phaseIndex, jointIndex1, dnac2::ConstArrayView<float>{prevJoint2});
    currentRig->calculateDelta(*prevRig, deltaRig);
    const auto joints = deltaRig.getJointDeltas(expressionIndex, phaseIndex);
    std::vector<float> joint1, joint2;
    joint1.assign(joints.begin(), joints.begin() + 9);
    joint2.assign(joints.begin() + 9, joints.end());
    ASSERT_EQ(joint1.size(), deltaJoint1.size());
    ASSERT_EQ(joint2.size(), deltaJoint2.size());
    ASSERT_ELEMENTS_NEAR(deltaJoint1, joint1, deltaJoint1.size(), 0.0001f);
    ASSERT_ELEMENTS_NEAR(deltaJoint2, joint2, deltaJoint2.size(), 0.0001f);
}

TEST_F(RigTest, CalculateDeltaCorrectiveBlendShapes) {
    const std::array<std::uint32_t, 3> currentVertexIndices{0, 1, 2};
    const std::array<std::uint32_t, 2> prevVertexIndices{1, 2};
    const std::array<tdm::fvec3, 3> currentDelta{tdm::fvec3{4.0f, 4.0f, 4.0f},
                                                 tdm::fvec3{5.0f, 5.0f, 5.0f},
                                                 tdm::fvec3{6.0f, 6.0f, 6.0f}};
    const std::array<tdm::fvec3, 2> prevDelta{tdm::fvec3{3.0f, 3.0f, 3.0f}, tdm::fvec3{2.0f, 2.0f, 2.0f}};
    const std::array<tdm::fvec3, 3> deltaDelta{tdm::fvec3{4.0f, 4.0f, 4.0f},
                                               tdm::fvec3{2.0f, 2.0f, 2.0f},
                                               tdm::fvec3{4.0f, 4.0f, 4.0f}};
    const std::uint16_t expressionIndex = 2;
    const std::uint16_t meshIndex = 0;

    auto prevRig = dnac2::makeScoped<dnac2::Rig>(&rdfReader, &dnaReader);
    auto currentRig = dnac2::makeScoped<dnac2::Rig>(&rdfReader, &dnaReader);
    dnac2::RigDelta deltaRig{dnac2::ConstArrayView<std::uint16_t>{&expressionIndex, 1u}, &rdfReader, &memRes};

    currentRig->setCorrectiveBlendShape(expressionIndex,
                                        phaseIndex,
                                        meshIndex,
                                        dnac2::ConstArrayView<std::uint32_t>{currentVertexIndices},
                                        dnac2::ConstArrayView<tdm::fvec3>{currentDelta});
    prevRig->setCorrectiveBlendShape(expressionIndex,
                                     phaseIndex,
                                     meshIndex,
                                     dnac2::ConstArrayView<std::uint32_t>{prevVertexIndices},
                                     dnac2::ConstArrayView<tdm::fvec3>{prevDelta});
    currentRig->calculateDelta(*prevRig, deltaRig);
    const auto deltas = deltaRig.getCorrectiveBlendShapeDeltas(2, phaseIndex, 0);
    const auto vertexIndices = deltaRig.getCorrectiveBlendShapeVertexIndices(2, phaseIndex, 0);

    ASSERT_EQ(deltas.size(), deltaDelta.size());
    ASSERT_ELEMENTS_AND_SIZE_EQ(vertexIndices, currentVertexIndices);
    for (std::size_t idx = 0; idx < deltas.size(); ++idx) {
        ASSERT_ELEMENTS_NEAR(deltas[idx], deltaDelta[idx], 3, 0.0001f);
    }
}

TEST_F(RigTest, GetDeltaNoExpressions) {
    auto prevRig = dnac2::makeScoped<dnac2::Rig>(&rdfReader, &dnaReader);
    auto currentRig = dnac2::makeScoped<dnac2::Rig>(&rdfReader, &dnaReader);
    const std::uint16_t expressionIndex = 0;

    dnac2::RigDelta deltaRig{{}, &rdfReader, &memRes};

    currentRig->calculateDelta(*prevRig, deltaRig);
    deltaRig.getJointDeltas(expressionIndex, phaseIndex);

    const auto error = dnac2::Status::get();
    ASSERT_EQ(error, dnac2::RigDelta::NoDeltaForExpressionError);
    ASSERT_STREQ(error.message, "Expression index (0) not found in RigDelta.");
}

TEST_F(RigTest, GetDeltaMissingExpression) {
    auto prevRig = dnac2::makeScoped<dnac2::Rig>(&rdfReader, &dnaReader);
    auto currentRig = dnac2::makeScoped<dnac2::Rig>(&rdfReader, &dnaReader);
    const std::uint16_t expressionIndex = 0;

    dnac2::RigDelta deltaRig{dnac2::ConstArrayView<std::uint16_t>{&expressionIndex, 1u}, &rdfReader, &memRes};

    currentRig->calculateDelta(*prevRig, deltaRig);
    deltaRig.getJointDeltas(expressionIndex, phaseIndex);

    ASSERT_TRUE(dnac2::Status::isOk());

    deltaRig.getJointDeltas(expressionIndex + 1, phaseIndex);

    const auto error = dnac2::Status::get();
    ASSERT_EQ(error, dnac2::RigDelta::NoDeltaForExpressionError);
    ASSERT_STREQ(error.message, "Expression index (1) not found in RigDelta.");
}

TEST_F(RigTest, CalculateDeltaMissingExpression) {
    auto prevRig = dnac2::makeScoped<dnac2::Rig>(&rdfReader, &dnaReader);
    auto currentRig = dnac2::makeScoped<dnac2::Rig>(&rdfReader, &dnaReader);
    const std::uint16_t expressionIndex = 100;

    dnac2::RigDelta deltaRig{dnac2::ConstArrayView<std::uint16_t>{&expressionIndex, 1u}, &rdfReader, &memRes};

    currentRig->calculateDelta(*prevRig, deltaRig);

    const auto error = dnac2::Status::get();
    ASSERT_EQ(error, dnac2::Rig::ExpressionIndexOutOfBounds);
    ASSERT_STREQ(error.message, "Expression index out of bounds. Expression (100) does not exist in Rig (expression count: 4).");
}

namespace {

class ExpressionRegionsTest : public ::testing::Test {
protected:
    void SetUp() override {
        sc::StatusProvider provider{};
        provider.reset();
        ASSERT_TRUE(dnac2::Status::isOk());
        rig = dnac2::makeScoped<dnac2::Rig>(&rdfReader, &dnaReader);
        ASSERT_TRUE(dnac2::Status::isOk());
    }

    void TearDown() override {
    }

protected:
    dnac2::DefaultMemoryResource memRes;
    expressionregionstest::RDFReader rdfReader{&memRes};
    expressionregionstest::DNAReader dnaReader{&memRes};
    dnac2::ScopedPtr<dnac2::Rig> rig;
};

}  // namespace

TEST_F(ExpressionRegionsTest, SetJointInRegion) {
    const std::array<float, 9> absJoint{-0.5f, -0.5f, -0.5f, -10.0f, -20.0f, -30.0f, -0.8f, -0.8f, -0.8f};
    const std::uint16_t expressionIndex = 0;  // neck_stretch
    const std::uint16_t jointIndex = 1;

    rig->setJointAbsolute(expressionIndex, phaseIndex, jointIndex, dnac2::ConstArrayView<float>{absJoint});
    const auto result = rig->getJointAbsolute(expressionIndex, phaseIndex, jointIndex);

    ASSERT_ELEMENTS_NEAR(result, absJoint, absJoint.size(), 0.0001f);
    ASSERT_EQ(rig->getDirtyExpressionIndices().size(), 15u);
}

TEST_F(ExpressionRegionsTest, SetJointNotInRegion) {
    const std::array<float, 9> absJoint{-0.5f, -0.5f, -0.5f, -10.0f, -20.0f, -30.0f, -0.8f, -0.8f, -0.8f};
    const std::array<float, 9> expected{6.0f, 6.0f, 6.0f, 0.0f, 0.0f, 0.0f, 1.0f, 1.0f, 1.0f};
    const std::uint16_t expressionIndex = 0;  // neck_stretch
    const std::uint16_t jointIndex = 6;

    rig->setJointAbsolute(expressionIndex, phaseIndex, jointIndex, dnac2::ConstArrayView<float>{absJoint});
    const auto result = rig->getJointAbsolute(expressionIndex, phaseIndex, jointIndex);

    ASSERT_ELEMENTS_NEAR(result, expected, absJoint.size(), 0.0001f);
    ASSERT_EQ(rig->getDirtyExpressionIndices().size(), 0u);
}

TEST_F(ExpressionRegionsTest, SetJointsAllInRegion) {
    const std::uint16_t expressionIndex = 16;  // NKstretch_Mstretch_tgtIndex
    const std::array<float, 72> absJoints{
        0.5f,   0.5f,   0.5f,   10.0f,  20.0f,  30.0f,  0.8f,   0.8f,   0.8f,   -0.5f, -0.5f, -0.5f, -10.0f, -20.0f, -30.0f,
        -0.8f,  -0.8f,  -0.8f,  0.5f,   0.5f,   0.5f,   10.0f,  20.0f,  30.0f,  0.8f,  0.8f,  0.8f,  -0.5f,  -0.5f,  -0.5f,
        -10.0f, -20.0f, -30.0f, -0.8f,  -0.8f,  -0.8f,  0.5f,   0.5f,   0.5f,   10.0f, 20.0f, 30.0f, 0.8f,   0.8f,   0.8f,
        -0.5f,  -0.5f,  -0.5f,  -10.0f, -20.0f, -30.0f, -0.8f,  -0.8f,  -0.8f,  0.5f,  0.5f,  0.5f,  10.0f,  20.0f,  30.0f,
        0.8f,   0.8f,   0.8f,   -0.5f,  -0.5f,  -0.5f,  -10.0f, -20.0f, -30.0f, -0.8f, -0.8f, -0.8f};
    rig->setJointsAbsolute(expressionIndex, phaseIndex, dnac2::ConstArrayView<float>{absJoints});
    const auto result = rig->getJointsAbsolute(expressionIndex, phaseIndex);
    ASSERT_ELEMENTS_NEAR(result, absJoints, absJoints.size(), 0.0001f);
    ASSERT_EQ(rig->getDirtyExpressionIndices().size(), 8u);
}

TEST_F(ExpressionRegionsTest, SetJointsNotAllInRegion) {
    const std::uint16_t expressionIndex = 8;  // NKstretch_Jopen_tgt
    const std::array<float, 72> absJoints{
        0.5f,   0.5f,   0.5f,   10.0f,  20.0f,  30.0f,  0.8f,   0.8f,   0.8f,   -0.5f, -0.5f, -0.5f, -10.0f, -20.0f, -30.0f,
        -0.8f,  -0.8f,  -0.8f,  0.5f,   0.5f,   0.5f,   10.0f,  20.0f,  30.0f,  0.8f,  0.8f,  0.8f,  -0.5f,  -0.5f,  -0.5f,
        -10.0f, -20.0f, -30.0f, -0.8f,  -0.8f,  -0.8f,  0.5f,   0.5f,   0.5f,   10.0f, 20.0f, 30.0f, 0.8f,   0.8f,   0.8f,
        -0.5f,  -0.5f,  -0.5f,  -10.0f, -20.0f, -30.0f, -0.8f,  -0.8f,  -0.8f,  0.5f,  0.5f,  0.5f,  10.0f,  20.0f,  30.0f,
        0.8f,   0.8f,   0.8f,   -0.5f,  -0.5f,  -0.5f,  -10.0f, -20.0f, -30.0f, -0.8f, -0.8f, -0.8f};

    const std::array<float, 72> expected{
        0.5f, 0.5f, 0.5f, 10.0f, 20.0f, 30.0f, 0.8f, 0.8f, 0.8f, -0.5f, -0.5f, -0.5f, -10.0f, -20.0f, -30.0f, -0.8f, -0.8f, -0.8f,
        0.5f, 0.5f, 0.5f, 10.0f, 20.0f, 30.0f, 0.8f, 0.8f, 0.8f, -0.5f, -0.5f, -0.5f, -10.0f, -20.0f, -30.0f, -0.8f, -0.8f, -0.8f,
        4.0f, 4.0f, 4.0f, 0.0f,  0.0f,  0.0f,  1.0f, 1.0f, 1.0f, -0.5f, -0.5f, -0.5f, -10.0f, -20.0f, -30.0f, -0.8f, -0.8f, -0.8f,
        6.0f, 6.0f, 6.0f, 0.0f,  0.0f,  0.0f,  1.0f, 1.0f, 1.0f, 7.0f,  7.0f,  7.0f,  0.0f,   0.0f,   0.0f,   1.0f,  1.0f,  1.0f};

    rig->setJointsAbsolute(expressionIndex, phaseIndex, dnac2::ConstArrayView<float>{absJoints});
    const auto result = rig->getJointsAbsolute(expressionIndex, phaseIndex);
    ASSERT_ELEMENTS_NEAR(result, expected, absJoints.size(), 0.0001f);
    ASSERT_EQ(rig->getDirtyExpressionIndices().size(), 8u);
}

namespace {

class JointsOnlyDNABlendshapesRDFTest : public ::testing::Test {
protected:
    void SetUp() override {
        sc::StatusProvider provider{};
        provider.reset();
        ASSERT_TRUE(dnac2::Status::isOk());
    }

    void TearDown() override {
    }

protected:
    dnac2::DefaultMemoryResource memRes;
    invalidrigtest::BlendshapesRDFReader rdfReader{&memRes};
    invalidrigtest::NoBlendshapesDNAReader dnaReader{&memRes};
    dnac2::ScopedPtr<dnac2::Rig> rig;
};

class BlendshapesDNAJointsOnlyRDFTest : public ::testing::Test {
protected:
    void SetUp() override {
        sc::StatusProvider provider{};
        provider.reset();
        ASSERT_TRUE(dnac2::Status::isOk());
    }

    void TearDown() override {
    }

protected:
    dnac2::DefaultMemoryResource memRes;
    invalidrigtest::NoBlendshapesRDFReader rdfReader{&memRes};
    invalidrigtest::BlendshapesDNAReader dnaReader{&memRes};
    dnac2::ScopedPtr<dnac2::Rig> rig;
};

class BlendshapesDNABlendshapesRDFTest : public ::testing::Test {
protected:
    void SetUp() override {
        sc::StatusProvider provider{};
        provider.reset();
        ASSERT_TRUE(dnac2::Status::isOk());
    }

    void TearDown() override {
    }

protected:
    dnac2::DefaultMemoryResource memRes;
    invalidrigtest::BlendshapesRDFReader rdfReader{&memRes};
    invalidrigtest::BlendshapesDNAReader dnaReader{&memRes};
    dnac2::ScopedPtr<dnac2::Rig> rig;
};

class BlendshapesDNABlendshapesRDFDifferentChannelsPerLODTest : public ::testing::Test {
protected:
    void SetUp() override {
        sc::StatusProvider provider{};
        provider.reset();
        ASSERT_TRUE(dnac2::Status::isOk());
    }

    void TearDown() override {
    }

protected:
    dnac2::DefaultMemoryResource memRes;
    invalidrigtest::BlendshapesRDFReaderDifferentChannelsPerLOD rdfReader{&memRes};
    invalidrigtest::BlendshapesDNAReader dnaReader{&memRes};
    dnac2::ScopedPtr<dnac2::Rig> rig;
};

class JointsOnlyDNAJointsOnlyRDFTest : public ::testing::Test {
protected:
    void SetUp() override {
        sc::StatusProvider provider{};
        provider.reset();
        ASSERT_TRUE(dnac2::Status::isOk());
    }

    void TearDown() override {
    }

protected:
    dnac2::DefaultMemoryResource memRes;
    invalidrigtest::NoBlendshapesRDFReader rdfReader{&memRes};
    invalidrigtest::NoBlendshapesDNAReader dnaReader{&memRes};
    dnac2::ScopedPtr<dnac2::Rig> rig;
};

}  // namespace

TEST_F(JointsOnlyDNABlendshapesRDFTest, JointsOnlyDNABlendshapesRDFTest) {
    rig = dnac2::makeScoped<dnac2::Rig>(&rdfReader, &dnaReader);
    const auto error = dnac2::Status::get();
    ASSERT_EQ(error, dnac2::Rig::IncompatibleRDFAndDNAError);
    ASSERT_STREQ(error.message, "RDF has blendshapes, while DNA is joints only.");
}

TEST_F(BlendshapesDNAJointsOnlyRDFTest, BlendshapesDNAJointsOnlyRDFTest) {
    rig = dnac2::makeScoped<dnac2::Rig>(&rdfReader, &dnaReader);
    const auto error = dnac2::Status::get();
    ASSERT_EQ(error, dnac2::Rig::IncompatibleRDFAndDNAError);
    ASSERT_STREQ(error.message, "RDF is joints only, while DNA has blendshapes.");
}

TEST_F(BlendshapesDNABlendshapesRDFTest, BlendshapesDNABlendshapesRDFTest) {
    rig = dnac2::makeScoped<dnac2::Rig>(&rdfReader, &dnaReader);
    ASSERT_TRUE(dnac2::Status::isOk());
}

TEST_F(BlendshapesDNABlendshapesRDFDifferentChannelsPerLODTest, BlendshapesDNABlendshapesRDFDifferentChannelsPerLODTest) {
    rig = dnac2::makeScoped<dnac2::Rig>(&rdfReader, &dnaReader);
    const auto error = dnac2::Status::get();
    ASSERT_EQ(error, dnac2::Rig::IncompatibleRDFAndDNAError);
    ASSERT_STREQ(error.message,
                 "Blend shape channel index in RDF (1), does not match the blend shape channel index in DNA (0), on LOD (0).");
}

TEST_F(JointsOnlyDNAJointsOnlyRDFTest, JointsOnlyDNAJointsOnlyRDFTest) {
    rig = dnac2::makeScoped<dnac2::Rig>(&rdfReader, &dnaReader);
    ASSERT_TRUE(dnac2::Status::isOk());
}

namespace {

constexpr std::uint32_t indexCountBeyond16Bit = 65537u;

struct LargeMeshTopology {
    explicit LargeMeshTopology(dnac2::MemoryResource* memRes, std::uint32_t faces, std::uint32_t corners = 4u) :
        faceCount{faces},
        layoutCount{corners},
        positionCount{corners},
        indices{memRes},
        mismatchedIndices{memRes} {
        indices.resize(corners);
        std::iota(indices.begin(), indices.end(), 0u);
        mismatchedIndices = indices;
        mismatchedIndices.back() = indices.front();
    }

    std::uint32_t faceCount;
    std::uint32_t layoutCount;
    std::uint32_t positionCount;
    dnac2::Vector<std::uint32_t> indices;
    dnac2::Vector<std::uint32_t> mismatchedIndices;
    bool mismatchLastFace = false;
};

class LargeMeshRDFReader : public dnac2::FakeRDFReader {
public:
    explicit LargeMeshRDFReader(const LargeMeshTopology& topology_) :
        topology{topology_} {
    }

    std::uint16_t getMeshCount() const override {
        return 1u;
    }

    rdf::StringView getMeshName(std::uint16_t /*unused*/) const override {
        return {"mesh", 4u};
    }

    bool getMeshExportedToRig(std::uint16_t /*unused*/) const override {
        return true;
    }

    std::uint32_t getMeshFaceCount(std::uint16_t /*unused*/) const override {
        return topology.faceCount;
    }

    ConstArrayView<std::uint32_t> getMeshFaceVertexIndices(std::uint16_t /*unused*/, std::uint32_t faceIndex) const override {
        ++visitedFaces;
        if ((visitedFaces > topology.faceCount) || (topology.mismatchLastFace && (faceIndex == topology.faceCount - 1u))) {
            return {topology.mismatchedIndices.data(), topology.mismatchedIndices.size()};
        }
        return {topology.indices.data(), topology.indices.size()};
    }

    mutable std::uint32_t visitedFaces = 0u;

private:
    LargeMeshTopology topology;
};

class LargeMeshDNAReader : public dnac2::FakeDNACReader {
public:
    explicit LargeMeshDNAReader(const LargeMeshTopology& topology_) :
        topology{topology_} {
    }

    std::uint16_t getMeshCount() const override {
        return 1u;
    }

    dnac2::StringView getMeshName(std::uint16_t /*unused*/) const override {
        return {"mesh", 4u};
    }

    std::uint32_t getFaceCount(std::uint16_t /*unused*/) const override {
        return topology.faceCount;
    }

    ConstArrayView<std::uint32_t> getFaceVertexLayoutIndices(std::uint16_t /*unused*/, std::uint32_t /*unused*/) const override {
        return {topology.indices.data(), topology.layoutCount};
    }

    ConstArrayView<std::uint32_t> getVertexLayoutPositionIndices(std::uint16_t /*unused*/) const override {
        return {topology.indices.data(), topology.positionCount};
    }

private:
    LargeMeshTopology topology;
};

class LargeMeshValidation : public ::testing::Test {
protected:
    dnac2::DefaultMemoryResource memRes;
};

class LargeMeshValidationTest : public LargeMeshValidation, public ::testing::WithParamInterface<std::uint32_t> {};

}  // namespace

TEST_P(LargeMeshValidationTest, ValidatesEveryFace) {
    const LargeMeshTopology topology{&memRes, GetParam()};
    LargeMeshRDFReader rdfReader{topology};
    LargeMeshDNAReader dnaReader{topology};
    auto rig = dnac2::makeScoped<dnac2::Rig>(&rdfReader, &dnaReader);
    ASSERT_TRUE(dnac2::Status::isOk());
    EXPECT_EQ(rdfReader.visitedFaces, topology.faceCount);
}

INSTANTIATE_TEST_SUITE_P(FaceCounts, LargeMeshValidationTest, ::testing::Values(65535u, 65536u, 1000000u));

TEST_F(LargeMeshValidation, RejectsMismatchBeyond16BitFaceIndex) {
    LargeMeshTopology topology{&memRes, indexCountBeyond16Bit};
    topology.mismatchLastFace = true;
    LargeMeshRDFReader rdfReader{topology};
    LargeMeshDNAReader dnaReader{topology};
    auto rig = dnac2::makeScoped<dnac2::Rig>(&rdfReader, &dnaReader);
    const auto error = dnac2::Status::get();
    ASSERT_EQ(error, dnac2::Rig::IncompatibleRDFAndDNAError);
    ASSERT_STREQ(error.message,
                 "The face vertex index for mesh `mesh` (0), face (65536) in RDF (0) does not match the face vertex "
                 "index for mesh `mesh` (0), face (65536) in DNA (3).");
    EXPECT_EQ(rdfReader.visitedFaces, topology.faceCount);
}

TEST_F(LargeMeshValidation, ValidatesPolygonBeyond16BitLayoutIndex) {
    const LargeMeshTopology topology{&memRes, 1u, indexCountBeyond16Bit};
    LargeMeshRDFReader rdfReader{topology};
    LargeMeshDNAReader dnaReader{topology};
    auto rig = dnac2::makeScoped<dnac2::Rig>(&rdfReader, &dnaReader);
    EXPECT_TRUE(dnac2::Status::isOk());
}

TEST_F(LargeMeshValidation, RejectsMismatchBeyond16BitLayoutIndex) {
    LargeMeshTopology topology{&memRes, 1u, indexCountBeyond16Bit};
    topology.mismatchLastFace = true;
    LargeMeshRDFReader rdfReader{topology};
    LargeMeshDNAReader dnaReader{topology};
    auto rig = dnac2::makeScoped<dnac2::Rig>(&rdfReader, &dnaReader);
    const auto error = dnac2::Status::get();
    ASSERT_EQ(error, dnac2::Rig::IncompatibleRDFAndDNAError);
    ASSERT_STREQ(error.message,
                 "The face vertex index for mesh `mesh` (0), face (0) in RDF (0) does not match the face vertex index "
                 "for mesh `mesh` (0), face (0) in DNA (65536).");
}

namespace {

class InvalidFaceLayoutIndexTest : public LargeMeshValidation, public ::testing::WithParamInterface<std::uint32_t> {};

}  // namespace

TEST_P(InvalidFaceLayoutIndexTest, ReportsErrorWithoutDereferencingInvalidIndex) {
    LargeMeshTopology topology{&memRes, 1u};
    topology.indices[0] = GetParam();
    LargeMeshRDFReader rdfReader{topology};
    LargeMeshDNAReader dnaReader{topology};
    auto rig = dnac2::makeScoped<dnac2::Rig>(&rdfReader, &dnaReader);
    const auto error = dnac2::Status::get();
    ASSERT_EQ(error, dnac2::Rig::IncompatibleRDFAndDNAError);
    const auto expected = "The face vertex layout index (" + std::to_string(GetParam()) +
                          ") for mesh `mesh` (0), face (0) in DNA is out of bounds (layout count: 4).";
    EXPECT_STREQ(error.message, expected.c_str());
}

INSTANTIATE_TEST_SUITE_P(InvalidIndices,
                         InvalidFaceLayoutIndexTest,
                         ::testing::Values(4u, 5u, std::numeric_limits<std::uint32_t>::max()));

TEST_F(LargeMeshValidation, RejectsFaceReferencingEmptyLayoutArray) {
    LargeMeshTopology topology{&memRes, 1u};
    topology.positionCount = 0u;
    LargeMeshRDFReader rdfReader{topology};
    LargeMeshDNAReader dnaReader{topology};
    auto rig = dnac2::makeScoped<dnac2::Rig>(&rdfReader, &dnaReader);
    const auto error = dnac2::Status::get();
    ASSERT_EQ(error, dnac2::Rig::IncompatibleRDFAndDNAError);
    ASSERT_STREQ(error.message,
                 "The face vertex layout index (0) for mesh `mesh` (0), face (0) in DNA is out of bounds "
                 "(layout count: 0).");
}

TEST_F(LargeMeshValidation, ReportsLargeFaceCornerCountMismatch) {
    LargeMeshTopology topology{&memRes, 1u, indexCountBeyond16Bit};
    --topology.layoutCount;
    LargeMeshRDFReader rdfReader{topology};
    LargeMeshDNAReader dnaReader{topology};
    auto rig = dnac2::makeScoped<dnac2::Rig>(&rdfReader, &dnaReader);
    const auto error = dnac2::Status::get();
    ASSERT_EQ(error, dnac2::Rig::IncompatibleRDFAndDNAError);
    ASSERT_STREQ(error.message,
                 "The face vertex indices count for mesh `mesh` (0), face (0) in RDF (65537) does not match the face "
                 "indices count for mesh `mesh` (0), face (0) in DNA (65536).");
}

TEST_F(LargeMeshValidation, ReportsEmptyFaceCornerCountMismatchBeforeIndexLookup) {
    LargeMeshTopology topology{&memRes, 1u};
    topology.layoutCount = 0u;
    LargeMeshRDFReader rdfReader{topology};
    LargeMeshDNAReader dnaReader{topology};
    auto rig = dnac2::makeScoped<dnac2::Rig>(&rdfReader, &dnaReader);
    const auto error = dnac2::Status::get();
    ASSERT_EQ(error, dnac2::Rig::IncompatibleRDFAndDNAError);
    ASSERT_STREQ(error.message,
                 "The face vertex indices count for mesh `mesh` (0), face (0) in RDF (4) does not match the face "
                 "indices count for mesh `mesh` (0), face (0) in DNA (0).");
}

}  // namespace dnac2
