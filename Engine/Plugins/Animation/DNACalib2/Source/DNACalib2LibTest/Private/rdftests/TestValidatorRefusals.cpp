// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "rdftests/TestRigDefinitionReaderWriter.h"

#include "rdf/Validator.h"

#include <cstdint>

namespace {

template<typename TReaderWriterPair>
class ValidatorRefusalTest : public RigDefinitionReaderWriterTest<TReaderWriterPair> {
protected:
    // The validator demands exactly one root joint and a symmetry entry per joint; the region gives the joint cache a
    // mapping to look up.
    void authorMinimalRig() {
        this->writer->setJointName(0u, "joint");
        const std::uint16_t hierarchy[] = {0u};
        this->writer->setJointHierarchy(hierarchy, 1u);
        const std::uint16_t mappings[] = {0u};
        this->writer->setSymmetryJointMappings(mappings, 1u);
        const rdf::SymmetrySide sides[] = {rdf::SymmetrySide::NoSymmetry};
        this->writer->setSymmetryJointSides(sides, 1u);
        authorRegion(0u, "region");
    }

    void authorRegion(std::uint16_t index, const char* name) {
        this->writer->setRegionName(index, name);
        const std::uint16_t regionJoints[] = {0u};
        this->writer->setRegionJointIndices(index, regionJoints, 1u);
    }

    void authorExpression(std::uint16_t index,
                          const char* name,
                          rdf::ExpressionType type,
                          rdf::ExpressionFunctionType functionType,
                          std::uint16_t functionIndex) {
        this->writer->setExpressionName(index, name);
        this->writer->setExpressionType(index, type);
        this->writer->setExpressionFunctionType(index, functionType);
        this->writer->setExpressionFunctionIndex(index, functionIndex);
    }

    void authorMainExpressionOverRegion(std::uint16_t index, const char* name) {
        authorExpression(index, name, rdf::ExpressionType::Main, rdf::ExpressionFunctionType::NoOperation, 0u);
        const std::uint16_t regionIndices[] = {0u};
        this->writer->setExpressionRegionIndices(index, regionIndices, 1u);
    }

    void authorPSDDefinition(std::uint16_t complexIndex, std::uint16_t targetIndex, std::uint16_t correctiveIndex) {
        this->writer->setPSDDefinitionName(0u, "psd");
        this->writer->setPSDDefinitionComplexExpressionIndex(0u, complexIndex);
        this->writer->setPSDDefinitionTargetExpressionIndex(0u, targetIndex);
        this->writer->setPSDDefinitionCorrectiveExpressionIndex(0u, correctiveIndex);
    }

    // A well-formed PSD setup: complex expression 2 sums expressions 0 and 1, corrective 4 subtracts target 3 from it,
    // and PSD net 0 drives corrective 4 through the control the validator pairs with the net by name.
    void authorPSDNet(std::uint16_t inputExpressionIndex) {
        authorMainExpressionOverRegion(0u, "a");
        authorMainExpressionOverRegion(1u, "b");
        authorExpression(2u, "ab", rdf::ExpressionType::Main, rdf::ExpressionFunctionType::Sum, 0u);
        authorExpression(3u, "ab_tgt", rdf::ExpressionType::Main, rdf::ExpressionFunctionType::NoOperation, 0u);
        authorExpression(4u, "ab_cor", rdf::ExpressionType::Corrective, rdf::ExpressionFunctionType::Subtract, 0u);
        authorExpression(5u, "c", rdf::ExpressionType::Main, rdf::ExpressionFunctionType::NoOperation, 0u);
        const std::uint16_t sumIndices[] = {0u, 1u};
        const float sumMultipliers[] = {1.0f, 1.0f};
        this->writer->setSumExpressionFunctionExpressionIndices(0u, sumIndices, 2u);
        this->writer->setSumExpressionFunctionMultipliers(0u, sumMultipliers, 2u);
        this->writer->setSubtractExpressionFunctionMinuendExpressionIndex(0u, 2u);
        this->writer->setSubtractExpressionFunctionSubtrahendExpressionIndex(0u, 3u);
        this->writer->setPSDDefinitionName(0u, "ab");
        this->writer->setPSDDefinitionComplexExpressionIndex(0u, 2u);
        this->writer->setPSDDefinitionTargetExpressionIndex(0u, 3u);
        this->writer->setPSDDefinitionCorrectiveExpressionIndex(0u, 4u);
        this->writer->setControlName(0u, "CTRL_rigLogic.ab_cor");
        this->writer->setControlType(0u, rdf::ControlType::PSD);
        this->writer->setPSDNetName(0u, "ab_net");
        const std::uint16_t inputIndices[] = {inputExpressionIndex};
        this->writer->setPSDNetInputExpressionIndices(0u, inputIndices, 1u);
        this->writer->setPSDNetOutputExpressionIndex(0u, 4u);
        this->writer->setPSDNetPSDDefinitionIndex(0u, 0u);
    }

    void writeReadValidate() {
        this->writer->write();
        this->reader->read();
        ASSERT_TRUE(rdf::Status::isOk());
        this->reader->validate();
    }
};

}  // namespace

using TReaderWriterPairs =
    ::testing::Types<std::tuple<rdf::RigDefinitionBinaryStreamReaderImpl, rdf::RigDefinitionBinaryStreamWriterImpl>,
                     std::tuple<rdf::RigDefinitionJSONStreamReaderImpl, rdf::RigDefinitionJSONStreamWriterImpl>>;
TYPED_TEST_SUITE(ValidatorRefusalTest, TReaderWriterPairs, );

TYPED_TEST(ValidatorRefusalTest, ExpressionRegionIndexOutOfRangeIsRefused) {
    this->authorMinimalRig();
    this->authorExpression(0u, "expression", rdf::ExpressionType::Main, rdf::ExpressionFunctionType::NoOperation, 0u);
    const std::uint16_t regionIndices[] = {1u};
    this->writer->setExpressionRegionIndices(0u, regionIndices, 1u);
    this->writeReadValidate();
    ASSERT_FALSE(rdf::Status::isOk());
    ASSERT_EQ(rdf::Status::get().code, rdf::ExpressionRegionIndexOORError.code);
}

TYPED_TEST(ValidatorRefusalTest, ExpressionOverSecondOfTwoDistinctlyNamedRegionsIsAccepted) {
    this->authorMinimalRig();
    this->authorRegion(1u, "other");
    this->authorExpression(0u, "expression", rdf::ExpressionType::Main, rdf::ExpressionFunctionType::NoOperation, 0u);
    const std::uint16_t regionIndices[] = {1u};
    this->writer->setExpressionRegionIndices(0u, regionIndices, 1u);
    this->writeReadValidate();
    ASSERT_TRUE(rdf::Status::isOk());
    ASSERT_EQ(this->reader->getJointIndicesAffectedByExpression(0u).size(), 1u);
}

TYPED_TEST(ValidatorRefusalTest, ExpressionOverSecondOfTwoSameNamedRegionsIsRefused) {
    this->authorMinimalRig();
    this->authorRegion(1u, "region");
    this->authorExpression(0u, "expression", rdf::ExpressionType::Main, rdf::ExpressionFunctionType::NoOperation, 0u);
    const std::uint16_t regionIndices[] = {1u};
    this->writer->setExpressionRegionIndices(0u, regionIndices, 1u);
    this->writeReadValidate();
    ASSERT_FALSE(rdf::Status::isOk());
    ASSERT_EQ(rdf::Status::get().code, rdf::RegionDuplicateNameError.code);
}

TYPED_TEST(ValidatorRefusalTest, PSDDefinitionComplexExpressionIndexOutOfRangeIsRefused) {
    this->authorMinimalRig();
    this->authorMainExpressionOverRegion(0u, "expression");
    this->authorPSDDefinition(5u, 0u, 0u);
    this->writeReadValidate();
    ASSERT_FALSE(rdf::Status::isOk());
    ASSERT_EQ(rdf::Status::get().code, rdf::PSDDefComplexExprOORError.code);
}

TYPED_TEST(ValidatorRefusalTest, PSDDefinitionTargetExpressionIndexOutOfRangeIsRefused) {
    this->authorMinimalRig();
    this->authorMainExpressionOverRegion(0u, "expression");
    this->authorPSDDefinition(0u, 5u, 0u);
    this->writeReadValidate();
    ASSERT_FALSE(rdf::Status::isOk());
    ASSERT_EQ(rdf::Status::get().code, rdf::PSDDefTargetExprOORError.code);
}

TYPED_TEST(ValidatorRefusalTest, PSDDefinitionCorrectiveExpressionIndexOutOfRangeIsRefused) {
    this->authorMinimalRig();
    this->authorMainExpressionOverRegion(0u, "expression");
    this->authorPSDDefinition(0u, 0u, 5u);
    this->writeReadValidate();
    ASSERT_FALSE(rdf::Status::isOk());
    ASSERT_EQ(rdf::Status::get().code, rdf::PSDDefCorrectiveExprOORError.code);
}

TYPED_TEST(ValidatorRefusalTest, PSDNetInputInsideComplexSumIsAccepted) {
    this->authorMinimalRig();
    this->authorPSDNet(0u);
    this->writeReadValidate();
    ASSERT_TRUE(rdf::Status::isOk());
    ASSERT_EQ(this->reader->getJointIndicesAffectedByExpression(2u).size(), 1u);
}

TYPED_TEST(ValidatorRefusalTest, PSDNetInputOutsideComplexSumIsRefused) {
    this->authorMinimalRig();
    this->authorPSDNet(5u);
    this->writeReadValidate();
    ASSERT_FALSE(rdf::Status::isOk());
    ASSERT_EQ(rdf::Status::get().code, rdf::PSDNetInputExprNotInComplexSumError.code);
}

TYPED_TEST(ValidatorRefusalTest, TextureMapTypeIndexOutOfRangeIsRefused) {
    this->authorMinimalRig();
    this->writer->setTextureMapName(0u, "map");
    this->writer->setTextureMapTypeIndex(0u, 0u);
    this->writeReadValidate();
    ASSERT_FALSE(rdf::Status::isOk());
    ASSERT_EQ(rdf::Status::get().code, rdf::TextureMapTypeIndexOORError.code);
}

TYPED_TEST(ValidatorRefusalTest, MeshShaderIndexOutOfRangeVerdictSurvivesLaterVerifiers) {
    this->authorMinimalRig();
    this->writer->setMeshName(0u, "mesh");
    this->writer->setMeshShaderIndex(0u, 0u);
    this->writer->setTextureMapName(0u, "map");
    this->writer->setTextureMapTypeIndex(0u, 0u);
    this->writeReadValidate();
    ASSERT_FALSE(rdf::Status::isOk());
    ASSERT_EQ(rdf::Status::get().code, rdf::MeshShaderIndexOORError.code);
}
