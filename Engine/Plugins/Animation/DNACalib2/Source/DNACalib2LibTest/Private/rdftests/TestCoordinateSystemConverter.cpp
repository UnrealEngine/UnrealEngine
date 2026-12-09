// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "rdftests/TestRigDefinitionReaderWriter.h"

#include "rdf/RigDefinition.h"
#include "rdf/TypeDefs.h"

#include <tdm/TDM.h>

namespace {

template<typename TWriterImpl>
struct RawWriter;

template<>
struct RawWriter<rdf::RigDefinitionBinaryStreamWriterImpl> {
    static void write(rdf::BoundedIOStream* stream, rdf::RigDefinition& rigDefinition) {
        trio::StreamScope scope{stream};
        terse::BinaryOutputArchive<rdf::BoundedIOStream> archive{stream};
        archive << rigDefinition;
        archive.sync();
    }
};

template<>
struct RawWriter<rdf::RigDefinitionJSONStreamWriterImpl> {
    static void write(rdf::BoundedIOStream* stream, rdf::RigDefinition& rigDefinition) {
        trio::StreamScope scope{stream};
        terse::JSONOutputArchive<rdf::BoundedIOStream> archive{stream, 2u};
        archive << rigDefinition;
        archive.sync();
    }
};

// Convention: front = into screen = (0,0,1), back = towards viewer (out of screen) = (0,0,-1)
// Maya: X=left, Y=up, Z=front (right-handed, Y-up, Z into screen)
const rdf::CoordinateSystem mayaCoordinateSystem{rdf::Direction::left, rdf::Direction::up, rdf::Direction::front};
// UE: X=front, Y=right, Z=up (left-handed, Z-up, X into screen)
const rdf::CoordinateSystem ueCoordinateSystem{rdf::Direction::front, rdf::Direction::right, rdf::Direction::up};
// Rotated Maya: X=up, Y=right, Z=front (right-handed, X-up, Z into screen)
const rdf::CoordinateSystem rotatedCoordinateSystem{rdf::Direction::up, rdf::Direction::right, rdf::Direction::front};

const rdf::RotationSign positiveSigns{rdf::RotationDirection::positive,
                                      rdf::RotationDirection::positive,
                                      rdf::RotationDirection::positive};
const rdf::Vector3 testRotation{30.0f, -45.0f, 60.0f};

tdm::coord_sys toTdm(const rdf::CoordinateSystem& coordinateSystem) {
    return {static_cast<tdm::axis_dir>(coordinateSystem.xAxis),
            static_cast<tdm::axis_dir>(coordinateSystem.yAxis),
            static_cast<tdm::axis_dir>(coordinateSystem.zAxis)};
}

tdm::rot_sign toTdm(const rdf::RotationSign& rotationSign) {
    return {static_cast<tdm::rot_dir>(rotationSign.x),
            static_cast<tdm::rot_dir>(rotationSign.y),
            static_cast<tdm::rot_dir>(rotationSign.z)};
}

// Computes the expected converted rotation with the same TDM primitives the DNA library's
// CoordinateSystemConverter relies on, which makes equality here equality with DNA behavior.
rdf::Vector3 expectedRotation(const rdf::Vector3& rotation,
                              rdf::RotationUnit rotationUnit,
                              const rdf::CoordinateSystem& srcCS,
                              rdf::RotationSequence srcSeq,
                              const rdf::RotationSign& srcSign,
                              const rdf::CoordinateSystem& dstCS,
                              rdf::RotationSequence dstSeq,
                              const rdf::RotationSign& dstSign) {
    const bool degrees = (rotationUnit == rdf::RotationUnit::degrees);
    auto toRad = [degrees](float value) { return degrees ? tdm::frad{tdm::fdeg{value}} : tdm::frad{value}; };
    auto fromRad = [degrees](tdm::frad value) { return degrees ? tdm::fdeg{value}.value : value.value; };
    const tdm::frad3 src{toRad(rotation.x), toRad(rotation.y), toRad(rotation.z)};
    const tdm::frad3 dst = tdm::convert_rotation(src,
                                                 tdm::change_of_basis<float>(toTdm(srcCS), toTdm(dstCS)),
                                                 static_cast<tdm::rot_seq>(srcSeq),
                                                 toTdm(srcSign),
                                                 static_cast<tdm::rot_seq>(dstSeq),
                                                 toTdm(dstSign));
    return {fromRad(dst[0]), fromRad(dst[1]), fromRad(dst[2])};
}

void populate(rdf::RigDefinition& rigDefinition, rdf::RotationUnit rotationUnit = rdf::RotationUnit::degrees) {
    auto& descriptor = rigDefinition.descriptor;
    descriptor.translationUnit = rdf::TranslationUnit::cm;
    descriptor.rotationUnit = rotationUnit;
    descriptor.xAxis = mayaCoordinateSystem.xAxis;
    descriptor.yAxis = mayaCoordinateSystem.yAxis;
    descriptor.zAxis = mayaCoordinateSystem.zAxis;
    descriptor.rotationSequence = rdf::RotationSequence::xyz;
    descriptor.rotationSignX = rdf::RotationDirection::positive;
    descriptor.rotationSignY = rdf::RotationDirection::positive;
    descriptor.rotationSignZ = rdf::RotationDirection::positive;
    descriptor.faceWindingOrder = rdf::FaceWindingOrder::ccw;

    rdf::SplitJoints splitJoints{};
    splitJoints.jointGroupIndex = 0u;
    splitJoints.multiplier = 0.5f;
    splitJoints.rotationX = testRotation.x;
    splitJoints.rotationY = testRotation.y;
    splitJoints.rotationZ = testRotation.z;
    rigDefinition.splitJoints.push_back(splitJoints);

    rdf::Mesh mesh{nullptr};
    mesh.vertexCount = 4u;
    rdf::Face face{nullptr};
    const std::uint32_t vertexIndices[] = {0u, 1u, 2u, 3u};
    face.vertexIndices.assign(vertexIndices, vertexIndices + 4);
    mesh.faces.push_back(std::move(face));
    rigDefinition.meshes.push_back(std::move(mesh));
}

template<typename TReaderWriterPair>
class CoordinateSystemConverterTest : public RigDefinitionReaderWriterTest<TReaderWriterPair> {};

}  // namespace

using TReaderWriterPairs =
    ::testing::Types<std::tuple<rdf::RigDefinitionBinaryStreamReaderImpl, rdf::RigDefinitionBinaryStreamWriterImpl>,
                     std::tuple<rdf::RigDefinitionJSONStreamReaderImpl, rdf::RigDefinitionJSONStreamWriterImpl>>;
TYPED_TEST_SUITE(CoordinateSystemConverterTest, TReaderWriterPairs, );

TYPED_TEST(CoordinateSystemConverterTest, LoadV14FileYieldsDefaultsForNewFields) {
    rdf::RigDefinition rigDefinition{nullptr};
    rigDefinition.version = rdf::Version{1, 4};
    populate(rigDefinition);
    // Make sure the new fields hold non-default values in-memory; a v1.4 stream must not contain them.
    rigDefinition.descriptor.rotationSequence = rdf::RotationSequence::zyx;
    rigDefinition.descriptor.faceWindingOrder = rdf::FaceWindingOrder::cw;
    RawWriter<typename TestFixture::TStreamWriterImpl>::write(this->stream.get(), rigDefinition);

    this->reader->read();
    ASSERT_TRUE(rdf::Status::isOk());
    ASSERT_EQ(this->reader->getRotationSequence(), rdf::RotationSequence::xyz);
    ASSERT_EQ(this->reader->getRotationSign(), positiveSigns);
    ASSERT_EQ(this->reader->getFaceWindingOrder(), rdf::FaceWindingOrder::ccw);
    // Data following the descriptor parses correctly, i.e. the loader did not consume the new fields.
    ASSERT_EQ(this->reader->getSplitJointsCount(), 1u);
    {
        const auto actual = this->reader->getSplitJointsRotation(0u);
        ASSERT_NEAR(actual.x, testRotation.x, 0.0001f);
        ASSERT_NEAR(actual.y, testRotation.y, 0.0001f);
        ASSERT_NEAR(actual.z, testRotation.z, 0.0001f);
    }
}

TYPED_TEST(CoordinateSystemConverterTest, LoadUnsupportedVersionFails) {
    rdf::RigDefinition rigDefinition{nullptr};
    rigDefinition.version = rdf::Version{1, 20};
    populate(rigDefinition);
    RawWriter<typename TestFixture::TStreamWriterImpl>::write(this->stream.get(), rigDefinition);

    this->reader->read();
    ASSERT_FALSE(rdf::Status::isOk());
    ASSERT_EQ(rdf::Status::get().code, rdf::RigDefinitionStreamReader::VersionMismatchError.code);
}

TYPED_TEST(CoordinateSystemConverterTest, PreservePolicyKeepsData) {
    rdf::RigDefinition rigDefinition{nullptr};
    populate(rigDefinition);
    RawWriter<typename TestFixture::TStreamWriterImpl>::write(this->stream.get(), rigDefinition);

    rdf::Configuration config{};
    config.coordinateSystemTransformPolicy = rdf::CoordinateSystemTransformPolicy::Preserve;
    config.coordinateSystem = ueCoordinateSystem;
    auto testReader = pma::makeScoped<typename TestFixture::TStreamReader>(this->stream.get(), config);
    testReader->read();
    ASSERT_TRUE(rdf::Status::isOk());
    ASSERT_EQ(testReader->getCoordinateSystem(), mayaCoordinateSystem);
    ASSERT_EQ(testReader->getSplitJointsCount(), 1u);
    {
        const auto actual = testReader->getSplitJointsRotation(0u);
        ASSERT_NEAR(actual.x, testRotation.x, 0.0001f);
        ASSERT_NEAR(actual.y, testRotation.y, 0.0001f);
        ASSERT_NEAR(actual.z, testRotation.z, 0.0001f);
    }
    ASSERT_GE(testReader->getMeshCount(), 1u);
    ASSERT_GE(testReader->getMeshFaceCount(0u), 1u);
    const auto vertexIndices = testReader->getMeshFaceVertexIndices(0u, 0u);
    ASSERT_EQ(vertexIndices.size(), 4u);
    const std::uint32_t expected[] = {0u, 1u, 2u, 3u};
    ASSERT_ELEMENTS_EQ(vertexIndices, expected, 4u);
}

TYPED_TEST(CoordinateSystemConverterTest, TransformPolicyIsNoOpForMatchingConventions) {
    rdf::RigDefinition rigDefinition{nullptr};
    populate(rigDefinition);
    RawWriter<typename TestFixture::TStreamWriterImpl>::write(this->stream.get(), rigDefinition);

    rdf::Configuration config{};
    config.coordinateSystemTransformPolicy = rdf::CoordinateSystemTransformPolicy::Transform;
    config.coordinateSystem = mayaCoordinateSystem;
    auto testReader = pma::makeScoped<typename TestFixture::TStreamReader>(this->stream.get(), config);
    testReader->read();
    ASSERT_TRUE(rdf::Status::isOk());
    ASSERT_EQ(testReader->getCoordinateSystem(), mayaCoordinateSystem);
    ASSERT_EQ(testReader->getSplitJointsCount(), 1u);
    {
        const auto actual = testReader->getSplitJointsRotation(0u);
        ASSERT_NEAR(actual.x, testRotation.x, 0.0001f);
        ASSERT_NEAR(actual.y, testRotation.y, 0.0001f);
        ASSERT_NEAR(actual.z, testRotation.z, 0.0001f);
    }
}

TYPED_TEST(CoordinateSystemConverterTest, TransformAxisCycleConvertsRotationsKeepsWinding) {
    rdf::RigDefinition rigDefinition{nullptr};
    populate(rigDefinition);
    RawWriter<typename TestFixture::TStreamWriterImpl>::write(this->stream.get(), rigDefinition);

    rdf::Configuration config{};
    config.coordinateSystemTransformPolicy = rdf::CoordinateSystemTransformPolicy::Transform;
    config.coordinateSystem = rotatedCoordinateSystem;
    auto testReader = pma::makeScoped<typename TestFixture::TStreamReader>(this->stream.get(), config);
    testReader->read();
    ASSERT_TRUE(rdf::Status::isOk());
    ASSERT_EQ(testReader->getCoordinateSystem(), rotatedCoordinateSystem);
    ASSERT_EQ(testReader->getRotationSequence(), rdf::RotationSequence::xyz);
    ASSERT_EQ(testReader->getRotationSign(), positiveSigns);
    ASSERT_EQ(testReader->getFaceWindingOrder(), rdf::FaceWindingOrder::ccw);
    const auto expected = expectedRotation(testRotation,
                                           rdf::RotationUnit::degrees,
                                           mayaCoordinateSystem,
                                           rdf::RotationSequence::xyz,
                                           positiveSigns,
                                           rotatedCoordinateSystem,
                                           rdf::RotationSequence::xyz,
                                           positiveSigns);
    ASSERT_EQ(testReader->getSplitJointsCount(), 1u);
    const auto actual = testReader->getSplitJointsRotation(0u);
    ASSERT_NEAR(actual.x, expected.x, 0.0001f);
    ASSERT_NEAR(actual.y, expected.y, 0.0001f);
    ASSERT_NEAR(actual.z, expected.z, 0.0001f);

    // Both coordinate systems share the same handedness, so winding must not flip.
    ASSERT_GE(testReader->getMeshCount(), 1u);
    ASSERT_GE(testReader->getMeshFaceCount(0u), 1u);
    const auto vertexIndices = testReader->getMeshFaceVertexIndices(0u, 0u);
    ASSERT_EQ(vertexIndices.size(), 4u);
    const std::uint32_t expectedIndices[] = {0u, 1u, 2u, 3u};
    ASSERT_ELEMENTS_EQ(vertexIndices, expectedIndices, 4u);
}

TYPED_TEST(CoordinateSystemConverterTest, TransformHandednessFlipConvertsRotationsReversesWinding) {
    rdf::RigDefinition rigDefinition{nullptr};
    populate(rigDefinition);
    RawWriter<typename TestFixture::TStreamWriterImpl>::write(this->stream.get(), rigDefinition);

    rdf::Configuration config{};
    config.coordinateSystemTransformPolicy = rdf::CoordinateSystemTransformPolicy::Transform;
    config.coordinateSystem = ueCoordinateSystem;
    auto testReader = pma::makeScoped<typename TestFixture::TStreamReader>(this->stream.get(), config);
    testReader->read();
    ASSERT_TRUE(rdf::Status::isOk());
    ASSERT_EQ(testReader->getCoordinateSystem(), ueCoordinateSystem);
    ASSERT_EQ(testReader->getFaceWindingOrder(), rdf::FaceWindingOrder::ccw);
    const auto expected = expectedRotation(testRotation,
                                           rdf::RotationUnit::degrees,
                                           mayaCoordinateSystem,
                                           rdf::RotationSequence::xyz,
                                           positiveSigns,
                                           ueCoordinateSystem,
                                           rdf::RotationSequence::xyz,
                                           positiveSigns);
    ASSERT_EQ(testReader->getSplitJointsCount(), 1u);
    const auto actual = testReader->getSplitJointsRotation(0u);
    ASSERT_NEAR(actual.x, expected.x, 0.0001f);
    ASSERT_NEAR(actual.y, expected.y, 0.0001f);
    ASSERT_NEAR(actual.z, expected.z, 0.0001f);

    ASSERT_GE(testReader->getMeshCount(), 1u);
    ASSERT_GE(testReader->getMeshFaceCount(0u), 1u);
    const auto vertexIndices = testReader->getMeshFaceVertexIndices(0u, 0u);
    ASSERT_EQ(vertexIndices.size(), 4u);
    const std::uint32_t expectedIndices[] = {3u, 2u, 1u, 0u};
    ASSERT_ELEMENTS_EQ(vertexIndices, expectedIndices, 4u);
}

TYPED_TEST(CoordinateSystemConverterTest, TransformRespectsRadiansUnit) {
    rdf::RigDefinition rigDefinition{nullptr};
    populate(rigDefinition, rdf::RotationUnit::radians);
    RawWriter<typename TestFixture::TStreamWriterImpl>::write(this->stream.get(), rigDefinition);

    rdf::Configuration config{};
    config.coordinateSystemTransformPolicy = rdf::CoordinateSystemTransformPolicy::Transform;
    config.coordinateSystem = ueCoordinateSystem;
    auto testReader = pma::makeScoped<typename TestFixture::TStreamReader>(this->stream.get(), config);
    testReader->read();
    ASSERT_TRUE(rdf::Status::isOk());

    const auto expected = expectedRotation(testRotation,
                                           rdf::RotationUnit::radians,
                                           mayaCoordinateSystem,
                                           rdf::RotationSequence::xyz,
                                           positiveSigns,
                                           ueCoordinateSystem,
                                           rdf::RotationSequence::xyz,
                                           positiveSigns);
    ASSERT_EQ(testReader->getSplitJointsCount(), 1u);
    const auto actual = testReader->getSplitJointsRotation(0u);
    ASSERT_NEAR(actual.x, expected.x, 0.0001f);
    ASSERT_NEAR(actual.y, expected.y, 0.0001f);
    ASSERT_NEAR(actual.z, expected.z, 0.0001f);
}

TYPED_TEST(CoordinateSystemConverterTest, TransformSequenceAndSignsOnly) {
    rdf::RigDefinition rigDefinition{nullptr};
    populate(rigDefinition);
    RawWriter<typename TestFixture::TStreamWriterImpl>::write(this->stream.get(), rigDefinition);

    const rdf::RotationSign mixedSigns{rdf::RotationDirection::positive,
                                       rdf::RotationDirection::negative,
                                       rdf::RotationDirection::positive};
    rdf::Configuration config{};
    config.coordinateSystemTransformPolicy = rdf::CoordinateSystemTransformPolicy::Transform;
    config.coordinateSystem = mayaCoordinateSystem;
    config.rotationSequence = rdf::RotationSequence::zyx;
    config.rotationSign = mixedSigns;
    auto testReader = pma::makeScoped<typename TestFixture::TStreamReader>(this->stream.get(), config);
    testReader->read();
    ASSERT_TRUE(rdf::Status::isOk());
    ASSERT_EQ(testReader->getRotationSequence(), rdf::RotationSequence::zyx);
    ASSERT_EQ(testReader->getRotationSign(), mixedSigns);

    const auto expected = expectedRotation(testRotation,
                                           rdf::RotationUnit::degrees,
                                           mayaCoordinateSystem,
                                           rdf::RotationSequence::xyz,
                                           positiveSigns,
                                           mayaCoordinateSystem,
                                           rdf::RotationSequence::zyx,
                                           mixedSigns);
    ASSERT_EQ(testReader->getSplitJointsCount(), 1u);
    const auto actual = testReader->getSplitJointsRotation(0u);
    ASSERT_NEAR(actual.x, expected.x, 0.0001f);
    ASSERT_NEAR(actual.y, expected.y, 0.0001f);
    ASSERT_NEAR(actual.z, expected.z, 0.0001f);
}

TYPED_TEST(CoordinateSystemConverterTest, WriterAlwaysEmitsLatestVersion) {
    rdf::RigDefinition rigDefinition{nullptr};
    rigDefinition.version = rdf::Version{1, 4};
    populate(rigDefinition);
    RawWriter<typename TestFixture::TStreamWriterImpl>::write(this->stream.get(), rigDefinition);

    this->reader->read();
    ASSERT_TRUE(rdf::Status::isOk());

    // The writer always serializes the latest version regardless of what the reader loaded.
    this->writer->setRotationSequence(rdf::RotationSequence::yzx);
    this->writer->setFaceWindingOrder(rdf::FaceWindingOrder::cw);
    this->writer->write();
    this->reader->read();
    ASSERT_TRUE(rdf::Status::isOk());
    ASSERT_EQ(this->reader->getRotationSequence(), rdf::RotationSequence::yzx);
    ASSERT_EQ(this->reader->getFaceWindingOrder(), rdf::FaceWindingOrder::cw);
}

TYPED_TEST(CoordinateSystemConverterTest, V14RoundtripUpgradesToLatestVersion) {
    rdf::RigDefinition rigDefinition{nullptr};
    rigDefinition.version = rdf::Version{1, 4};
    populate(rigDefinition);
    RawWriter<typename TestFixture::TStreamWriterImpl>::write(this->stream.get(), rigDefinition);

    this->reader->read();
    ASSERT_TRUE(rdf::Status::isOk());

    // Transfer the loaded v1.4 data into the writer, then set the new fields that
    // v1.4 did not have (they defaulted on load) to known values.
    this->writer->setFrom(this->reader.get());
    this->writer->setRotationSequence(rdf::RotationSequence::yzx);
    this->writer->setFaceWindingOrder(rdf::FaceWindingOrder::cw);
    this->writer->write();
    this->reader->read();
    ASSERT_TRUE(rdf::Status::isOk());
    // New fields are present and hold the values we set.
    ASSERT_EQ(this->reader->getRotationSequence(), rdf::RotationSequence::yzx);
    ASSERT_EQ(this->reader->getFaceWindingOrder(), rdf::FaceWindingOrder::cw);
    // Data that existed in v1.4 survived the round-trip.
    ASSERT_EQ(this->reader->getSplitJointsCount(), 1u);
    {
        const auto actual = this->reader->getSplitJointsRotation(0u);
        ASSERT_NEAR(actual.x, testRotation.x, 0.0001f);
        ASSERT_NEAR(actual.y, testRotation.y, 0.0001f);
        ASSERT_NEAR(actual.z, testRotation.z, 0.0001f);
    }
    ASSERT_GE(this->reader->getMeshCount(), 1u);
    ASSERT_GE(this->reader->getMeshFaceCount(0u), 1u);
    const auto vertexIndices = this->reader->getMeshFaceVertexIndices(0u, 0u);
    ASSERT_EQ(vertexIndices.size(), 4u);
    const std::uint32_t expectedIndices[] = {0u, 1u, 2u, 3u};
    ASSERT_ELEMENTS_EQ(vertexIndices, expectedIndices, 4u);
}
