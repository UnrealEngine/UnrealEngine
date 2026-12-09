// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "dnactests/Defs.h"
#include "dnactests/commands/FakeDNACReader.h"
#include "dnactests/types/FakeRDFReader.h"

#include "dnacalib/DNACalib.h"
#include "dnacalib/TypeDefs.h"
#include "dnacalib/dna/DNA.h"
#include "dnacalib/dna/DNACalibDNAReaderImpl.h"
#include "dnacalib/rig/Export.h"
#include "dnacalib/types/expressions/ExpressionCalculationData.h"
#include "dnacalib/types/expressions/RawCalculationData.h"

#include <array>
#include <cstdint>
#include <numeric>

namespace dnac2 {

using namespace dnac2::ang_literals;

#ifdef _MSC_VER
    #pragma warning(disable : 4503)
#endif

namespace {

class ExportDNAReader : public FakeDNACReader {
public:
    explicit ExportDNAReader(dnac2::MemoryResource* memRes = nullptr) :
        rawControlNames{memRes},
        meshNames{memRes},
        blendShapeNames{memRes},
        jointGroupInputIndices{memRes},
        jointGroupOutputIndices{memRes},
        jointGroupJointIndices{memRes},
        jointIndicesPerLOD{memRes},
        blendShapeTargetToChannelIndices{memRes} {

        lodCount = 2u;

        meshNames = {"MX", "MA", "MB"};
        blendShapeNames = {"BrowDown", "BrowUp"};
        rawControlNames = {"CA", "CB", "CC", "CD", "CE", "CF"};
        blendShapeTargetToChannelIndices = {{}, {0, 1}, {0, 1}};

        jointGroupInputIndices = {{0, 1, 2, 3}, {0, 2, 4, 5}};
        jointGroupOutputIndices = {{9, 17, 18}, {27}};
        jointGroupJointIndices = {{2, 1}, {3}};
        jointGroupLods = {{3, 2}, {1, 0}};
        const std::uint16_t jointIndicesLOD0[] = {1, 2, 3};
        const std::uint16_t jointIndicesLOD1[] = {2};
        jointIndicesPerLOD.addIndices(0, jointIndicesLOD0, 3u);
        jointIndicesPerLOD.addIndices(1, jointIndicesLOD1, 1u);
        jointIndicesPerLOD.associateLODWithIndices(0, 0);
        jointIndicesPerLOD.associateLODWithIndices(1, 1);
    }

    dnac2::RotationUnit getRotationUnit() const override {
        return dnac2::RotationUnit::radians;
    }

    std::uint16_t getLODCount() const override {
        return lodCount;
    }

    std::uint16_t getRawControlCount() const override {
        return static_cast<std::uint16_t>(rawControlNames.size());
    }

    dnac2::StringView getRawControlName(std::uint16_t controlIndex) const override {
        return dnac2::StringView{rawControlNames[controlIndex].data(), rawControlNames[controlIndex].size()};
    }

    std::uint16_t getBlendShapeChannelCount() const override {
        return static_cast<std::uint16_t>(blendShapeNames.size());
    }

    dnac2::StringView getBlendShapeChannelName(std::uint16_t blendShapeChannelIndex) const override {
        return dnac2::StringView{blendShapeNames[blendShapeChannelIndex].data(), blendShapeNames[blendShapeChannelIndex].size()};
    }

    std::uint16_t getMeshCount() const override {
        return static_cast<std::uint16_t>(meshNames.size());
    }

    dnac2::StringView getMeshName(std::uint16_t meshIndex) const override {
        return dnac2::StringView{meshNames[meshIndex].data(), meshNames[meshIndex].size()};
    }

    std::uint16_t getJointGroupCount() const override {
        return 2u;
    }

    dnac2::ConstArrayView<std::uint16_t> getJointIndicesForLOD(std::uint16_t lod) const override {
        return jointIndicesPerLOD.getIndices(lod);
    }

    dnac2::ConstArrayView<std::uint16_t> getJointGroupInputIndices(std::uint16_t jointGroupIndex) const override {
        return dnac2::ConstArrayView<std::uint16_t>{jointGroupInputIndices[jointGroupIndex]};
    }

    dnac2::ConstArrayView<std::uint16_t> getJointGroupOutputIndices(std::uint16_t jointGroupIndex) const override {
        return dnac2::ConstArrayView<std::uint16_t>{jointGroupOutputIndices[jointGroupIndex]};
    }

    dnac2::ConstArrayView<std::uint16_t> getJointGroupJointIndices(std::uint16_t jointGroupIndex) const override {
        return dnac2::ConstArrayView<std::uint16_t>{jointGroupJointIndices[jointGroupIndex]};
    }

    dnac2::ConstArrayView<std::uint16_t> getJointGroupLODs(std::uint16_t jointGroupIndex) const override {
        return dnac2::ConstArrayView<std::uint16_t>{jointGroupLods[jointGroupIndex]};
    }

    std::uint16_t getBlendShapeTargetCount(std::uint16_t meshIndex) const override {
        return static_cast<std::uint16_t>(blendShapeTargetToChannelIndices[meshIndex].size());
    }

    std::uint16_t getBlendShapeChannelIndex(std::uint16_t meshIndex, std::uint16_t blendShapeTargetIndex) const override {
        return blendShapeTargetToChannelIndices[meshIndex][blendShapeTargetIndex];
    }

private:
    std::uint16_t lodCount;

    dnac2::Vector<dnac2::String<char>> rawControlNames;
    dnac2::Vector<dnac2::String<char>> meshNames;
    dnac2::Vector<dnac2::String<char>> blendShapeNames;

    dnac2::Matrix<std::uint16_t> jointGroupInputIndices;
    dnac2::Matrix<std::uint16_t> jointGroupOutputIndices;
    dnac2::Matrix<std::uint16_t> jointGroupJointIndices;
    dnac2::Matrix<std::uint16_t> jointGroupLods;
    dnac2::RawLODMapping jointIndicesPerLOD;

    dnac2::Matrix<std::uint16_t> blendShapeTargetToChannelIndices;
};

class ExportRDFReader : public dnac2::FakeRDFReader {
public:
    ExportRDFReader() {
        regionNames = {"R1", "R2"};
        regionJointIndices = {
            {2, 1},  // R1
            {3}      // R2
        };
        jointGroupJointIndices = {
            {2, 1},  // JG1
            {3}      // JG2
        };
    }

    std::uint16_t getRegionCount() const override {
        return static_cast<std::uint16_t>(regionNames.size());
    }

    dnac2::StringView getRegionName(std::uint16_t regionIndex) const override {
        return regionNames[regionIndex];
    }

    dnac2::ConstArrayView<std::uint16_t> getRegionJointIndices(std::uint16_t regionIndex) const override {
        return regionJointIndices[regionIndex];
    }

    dnac2::ConstArrayView<std::uint16_t> getJointGroupJointIndices(std::uint16_t jointGroupIndex) const override {
        return jointGroupJointIndices[jointGroupIndex];
    }

    std::uint16_t getJointGroupCount() const override {
        return static_cast<std::uint16_t>(jointGroupJointIndices.size());
    }

    dnac2::ConstArrayView<std::uint16_t> getDNAJointGroupJointIndices(std::uint16_t jointGroupIndex) const override {
        return jointGroupJointIndices[jointGroupIndex];
    }

private:
    dnac2::Vector<dnac2::String<char>> regionNames;
    dnac2::Matrix<std::uint16_t> regionJointIndices;
    dnac2::Matrix<std::uint16_t> jointGroupJointIndices;
};

class ExportTest : public ::testing::Test {
protected:
    void SetUp() override {
        ExportDNAReader fixtures;
        output = dnac2::makeScoped<dnac2::DNACalibDNAReader>(&fixtures);
    }

    void TearDown() override {
    }

protected:
    dnac2::ScopedPtr<dnac2::DNACalibDNAReader, dnac2::FactoryDestroy<dnac2::DNACalibDNAReader>> output;
    ExportRDFReader rdfReader;
};

}  // namespace

TEST_F(ExportTest, ExportExpressionsToDNA) {
    dnac2::DefaultMemoryResource memRes{};
    const std::uint16_t phaseIndex = 0;

    dnac2::ExpressionCalculationData expressionCalculationData{&memRes};

    dnac2::RawExpression skipped{&memRes};

    dnac2::RawExpression browDown{&memRes};
    browDown.name = "BrowDown";
    browDown.controlIndex = 1;
    browDown.exportedToRig = true;
    browDown.meshIndices = {1, 2};
    browDown.deformationTypes = {dnac2::DeformationType::JointsAndBlendShapes, dnac2::DeformationType::JointsAndBlendShapes};
    browDown.phases.resize(phaseIndex + 1ul);
    browDown.phases[phaseIndex].joints = {dnac2::JointTransformationRad{},
                                          dnac2::JointTransformationRad{dnac2::fvec3{0.1f, 0.2f, 0.3f},
                                                                        dnac2::rad3{-0.1_frad, -0.0000008_frad, -0.3_frad},
                                                                        dnac2::fvec3{0.2f, 0.00000045f, 0.6f}},
                                          dnac2::JointTransformationRad{dnac2::fvec3{0.4f, 0.5f, 0.6f},
                                                                        dnac2::rad3{-0.4_frad, -0.5_frad, -0.6_frad},
                                                                        dnac2::fvec3{}},
                                          dnac2::JointTransformationRad{dnac2::fvec3{0.7f, 0.8f, 0.9f},
                                                                        dnac2::rad3{-0.7_frad, -0.8_frad, -0.9_frad},
                                                                        dnac2::fvec3{}}};

    dnac2::fvec3 maBrowDownDeltas[] = {dnac2::fvec3{1.0f, 2.0f, 3.0f}, dnac2::fvec3{-1.0f, -2.0f, -3.0f}};
    std::uint32_t maBrowDownIndices[] = {4, 6};
    dnac2::CorrectiveBlendShape maBrowDown{dnac2::ConstArrayView<std::uint32_t>{maBrowDownIndices, 2ul},
                                           dnac2::ConstArrayView<dnac2::fvec3>{maBrowDownDeltas, 2ul},
                                           64ul,
                                           &memRes};

    dnac2::fvec3 mbBrowDownDeltas[] = {dnac2::fvec3{2.0f, 4.0f, 8.0f}, dnac2::fvec3{-2.0f, -4.0f, -8.0f}};
    std::uint32_t mbBrowDownIndices[] = {1, 3};
    dnac2::CorrectiveBlendShape mbBrowDown{dnac2::ConstArrayView<std::uint32_t>{mbBrowDownIndices, 2ul},
                                           dnac2::ConstArrayView<dnac2::fvec3>{mbBrowDownDeltas, 2ul},
                                           64ul,
                                           &memRes};

    browDown.phases[phaseIndex].correctiveBlendShapes.push_back(maBrowDown);
    browDown.phases[phaseIndex].correctiveBlendShapes.push_back(mbBrowDown);

    dnac2::RawExpression browUp{&memRes};
    browUp.name = "BrowUp";
    browUp.controlIndex = 2;
    browUp.exportedToRig = true;
    browUp.meshIndices = {1, 2};
    browUp.deformationTypes = {dnac2::DeformationType::JointsAndBlendShapes, dnac2::DeformationType::JointsAndBlendShapes};
    browUp.phases.resize(phaseIndex + 1ul);
    browUp.phases[phaseIndex].joints = {dnac2::JointTransformationRad{},
                                        dnac2::JointTransformationRad{dnac2::fvec3{-0.15f, -0.25f, -0.35f},
                                                                      dnac2::rad3{0.15_frad, 0.0000005_frad, 0.35_frad},
                                                                      dnac2::fvec3{}},
                                        dnac2::JointTransformationRad{dnac2::fvec3{-0.45f, -0.55f, -0.65f},
                                                                      dnac2::rad3{0.45_frad, 0.55_frad, 0.65_frad},
                                                                      dnac2::fvec3{}},
                                        dnac2::JointTransformationRad{dnac2::fvec3{-0.75f, -0.85f, -0.0000009f},
                                                                      dnac2::rad3{0.75_frad, 0.85_frad, 0.95_frad},
                                                                      dnac2::fvec3{}}};

    dnac2::fvec3 maBrowUpDeltas[] = {dnac2::fvec3{4.0f, 6.0f, 8.0f}, dnac2::fvec3{-4.0f, -6.0f, -8.0f}};
    std::uint32_t maBrowUpIndices[] = {5, 9};
    dnac2::CorrectiveBlendShape maBrowUp{dnac2::ConstArrayView<std::uint32_t>{maBrowUpIndices, 2ul},
                                         dnac2::ConstArrayView<dnac2::fvec3>{maBrowUpDeltas, 2ul},
                                         64ul,
                                         &memRes};

    dnac2::fvec3 mbBrowUpDeltas[] = {dnac2::fvec3{5.0f, 3.0f, 1.0f}, dnac2::fvec3{-5.0f, -3.0f, -1.0f}};
    std::uint32_t mbBrowUpIndices[] = {2, 7};
    dnac2::CorrectiveBlendShape mbBrowUp{dnac2::ConstArrayView<std::uint32_t>{mbBrowUpIndices, 2ul},
                                         dnac2::ConstArrayView<dnac2::fvec3>{mbBrowUpDeltas, 2ul},
                                         64ul,
                                         &memRes};

    browUp.phases[phaseIndex].correctiveBlendShapes.push_back(maBrowUp);
    browUp.phases[phaseIndex].correctiveBlendShapes.push_back(mbBrowUp);

    dnac2::Vector<dnac2::RawExpression> expressions{skipped, browDown, browUp};
    dnac2::DNAExporter exporter{};
    exporter.setJointTranslationPruningThreshold(0.000001f);
    exporter.setJointRotationPruningThreshold(0.000001f);
    exporter.setJointScalePruningThreshold(0.000001f);
    exporter.exportExpressions(expressionCalculationData,
                               dnac2::ConstArrayView<dnac2::RawExpression>{expressions},
                               &rdfReader,
                               static_cast<dnac2::DNACalibDNAReaderImpl*>(output.get()));

    // Verify blend shapes

    ASSERT_EQ(output->getMeshCount(), 3);
    ASSERT_EQ(output->getBlendShapeTargetCount(0), 0);
    ASSERT_EQ(output->getBlendShapeTargetCount(1), 2);
    ASSERT_EQ(output->getBlendShapeTargetCount(2), 2);

    const dnac2::Vector<float> maBrowDownXs{1.0f, -1.0f};
    const dnac2::Vector<float> maBrowDownYs{2.0f, -2.0f};
    const dnac2::Vector<float> maBrowDownZs{3.0f, -3.0f};
    const dnac2::Vector<std::uint32_t> maBrowDownVertices{4, 6};
    ASSERT_EQ(output->getBlendShapeChannelIndex(1, 0), 0);
    ASSERT_EQ(output->getBlendShapeTargetDeltaCount(1, 0), maBrowDownXs.size());
    ASSERT_ELEMENTS_EQ(output->getBlendShapeTargetVertexIndices(1, 0), maBrowDownVertices, maBrowDownVertices.size());
    ASSERT_ELEMENTS_NEAR(output->getBlendShapeTargetDeltaXs(1, 0), maBrowDownXs, maBrowDownXs.size(), 0.0001f);
    ASSERT_ELEMENTS_NEAR(output->getBlendShapeTargetDeltaYs(1, 0), maBrowDownYs, maBrowDownYs.size(), 0.0001f);
    ASSERT_ELEMENTS_NEAR(output->getBlendShapeTargetDeltaZs(1, 0), maBrowDownZs, maBrowDownZs.size(), 0.0001f);

    const dnac2::Vector<float> maBrowUpXs{4.0f, -4.0f};
    const dnac2::Vector<float> maBrowUpYs{6.0f, -6.0f};
    const dnac2::Vector<float> maBrowUpZs{8.0f, -8.0f};
    const dnac2::Vector<std::uint32_t> maBrowUpVertices{5, 9};
    ASSERT_EQ(output->getBlendShapeChannelIndex(1, 1), 1);
    ASSERT_EQ(output->getBlendShapeTargetDeltaCount(1, 1), maBrowUpXs.size());
    ASSERT_ELEMENTS_EQ(output->getBlendShapeTargetVertexIndices(1, 1), maBrowUpVertices, maBrowUpVertices.size());
    ASSERT_ELEMENTS_NEAR(output->getBlendShapeTargetDeltaXs(1, 1), maBrowUpXs, maBrowUpXs.size(), 0.0001f);
    ASSERT_ELEMENTS_NEAR(output->getBlendShapeTargetDeltaYs(1, 1), maBrowUpYs, maBrowUpYs.size(), 0.0001f);
    ASSERT_ELEMENTS_NEAR(output->getBlendShapeTargetDeltaZs(1, 1), maBrowUpZs, maBrowUpZs.size(), 0.0001f);

    const dnac2::Vector<float> mbBrowDownXs{2.0f, -2.0f};
    const dnac2::Vector<float> mbBrowDownYs{4.0f, -4.0f};
    const dnac2::Vector<float> mbBrowDownZs{8.0f, -8.0f};
    const dnac2::Vector<std::uint32_t> mbBrowDownVertices{1, 3};
    ASSERT_EQ(output->getBlendShapeChannelIndex(2, 0), 0);
    ASSERT_EQ(output->getBlendShapeTargetDeltaCount(2, 0), mbBrowDownXs.size());
    ASSERT_ELEMENTS_EQ(output->getBlendShapeTargetVertexIndices(2, 0), mbBrowDownVertices, mbBrowDownVertices.size());
    ASSERT_ELEMENTS_NEAR(output->getBlendShapeTargetDeltaXs(2, 0), mbBrowDownXs, mbBrowDownXs.size(), 0.0001f);
    ASSERT_ELEMENTS_NEAR(output->getBlendShapeTargetDeltaYs(2, 0), mbBrowDownYs, mbBrowDownYs.size(), 0.0001f);
    ASSERT_ELEMENTS_NEAR(output->getBlendShapeTargetDeltaZs(2, 0), mbBrowDownZs, mbBrowDownZs.size(), 0.0001f);

    const dnac2::Vector<float> mbBrowUpXs{5.0f, -5.0f};
    const dnac2::Vector<float> mbBrowUpYs{3.0f, -3.0f};
    const dnac2::Vector<float> mbBrowUpZs{1.0f, -1.0f};
    const dnac2::Vector<std::uint32_t> mbBrowUpVertices{2, 7};
    ASSERT_EQ(output->getBlendShapeChannelIndex(2, 1), 1);
    ASSERT_EQ(output->getBlendShapeTargetDeltaCount(2, 1), mbBrowUpXs.size());
    ASSERT_ELEMENTS_EQ(output->getBlendShapeTargetVertexIndices(2, 1), mbBrowUpVertices, mbBrowUpVertices.size());
    ASSERT_ELEMENTS_NEAR(output->getBlendShapeTargetDeltaXs(2, 1), mbBrowUpXs, mbBrowUpXs.size(), 0.0001f);
    ASSERT_ELEMENTS_NEAR(output->getBlendShapeTargetDeltaYs(2, 1), mbBrowUpYs, mbBrowUpYs.size(), 0.0001f);
    ASSERT_ELEMENTS_NEAR(output->getBlendShapeTargetDeltaZs(2, 1), mbBrowUpZs, mbBrowUpZs.size(), 0.0001f);

    // Verify joints

    ASSERT_EQ(output->getJointGroupCount(), 2);

    const dnac2::Vector<std::uint16_t> jg0InputIndices = {0, 1, 2, 3};
    const dnac2::Vector<std::uint16_t> jg0OutputIndices = {18, 19, 20, 21, 22, 23, 9, 10, 11, 12, 14, 15, 17};
    const dnac2::Vector<std::uint16_t> jg0JointIndices = {2, 1};
    const dnac2::Vector<std::uint16_t> jg0LODs = {13, 6};
    const dnac2::Vector<float> jg0Values = {0.0f,  0.4f,   -0.45f, 0.0f,  0.0f,   0.5f,  -0.55f, 0.0f,  0.0f,   0.6f,  -0.65f,
                                            0.0f,  0.0f,   -0.4f,  0.45f, 0.0f,   0.0f,  -0.5f,  0.55f, 0.0f,   0.0f,  -0.6f,
                                            0.65f, 0.0f,   0.0f,   0.1f,  -0.15f, 0.0f,  0.0f,   0.2f,  -0.25f, 0.0f,  0.0f,
                                            0.3f,  -0.35f, 0.0f,   0.0f,  -0.1f,  0.15f, 0.0f,   0.0f,  -0.3f,  0.35f, 0.0f,
                                            0.0f,  0.2f,   0.0f,   0.0f,  0.0f,   0.6f,  0.0f,   0.0f};
    ASSERT_ELEMENTS_AND_SIZE_EQ(output->getJointGroupInputIndices(0), jg0InputIndices);
    ASSERT_ELEMENTS_AND_SIZE_EQ(output->getJointGroupOutputIndices(0), jg0OutputIndices);
    ASSERT_ELEMENTS_AND_SIZE_EQ(output->getJointGroupJointIndices(0), jg0JointIndices);
    ASSERT_ELEMENTS_AND_SIZE_EQ(output->getJointGroupLODs(0), jg0LODs);
    ASSERT_ELEMENTS_NEAR(output->getJointGroupValues(0), jg0Values, jg0Values.size(), 0.0001f);

    const dnac2::Vector<std::uint16_t> jg1InputIndices = {0, 2, 4, 5};
    const dnac2::Vector<std::uint16_t> jg1OutputIndices = {27, 28, 30, 31, 32};
    const dnac2::Vector<std::uint16_t> jg1JointIndices = {3};
    const dnac2::Vector<std::uint16_t> jg1LODs = {5, 0};
    const dnac2::Vector<float> jg1Values = {0.0f, -0.75f, 0.0f, 0.0f,  0.0f, -0.85f, 0.0f, 0.0f,  0.0f, 0.75f,
                                            0.0f, 0.0f,   0.0f, 0.85f, 0.0f, 0.0f,   0.0f, 0.95f, 0.0f, 0.0f};

    ASSERT_EQ(output->getJointGroupInputIndices(1).size(), jg1InputIndices.size());
    ASSERT_EQ(output->getJointGroupOutputIndices(1).size(), jg1OutputIndices.size());
    ASSERT_EQ(output->getJointGroupJointIndices(1).size(), jg1JointIndices.size());
    ASSERT_EQ(output->getJointGroupValues(1).size(), jg1Values.size());

    ASSERT_ELEMENTS_EQ(output->getJointGroupInputIndices(1), jg1InputIndices, jg1InputIndices.size());
    ASSERT_ELEMENTS_EQ(output->getJointGroupOutputIndices(1), jg1OutputIndices, jg1OutputIndices.size());
    ASSERT_ELEMENTS_EQ(output->getJointGroupJointIndices(1), jg1JointIndices, jg1JointIndices.size());
    ASSERT_ELEMENTS_EQ(output->getJointGroupLODs(1), jg1LODs, jg1LODs.size());
    ASSERT_ELEMENTS_NEAR(output->getJointGroupValues(1), jg1Values, jg1Values.size(), 0.0001f);
}

TEST_F(ExportTest, AllJointDeltasAreZeros) {
    dnac2::DefaultMemoryResource memRes{};
    const std::uint16_t phaseIndex = 0;

    dnac2::ExpressionCalculationData expressionCalculationData{&memRes};

    dnac2::RawExpression skipped{&memRes};

    dnac2::RawExpression browDown{&memRes};
    browDown.name = "BrowDown";
    browDown.controlIndex = 1;
    browDown.exportedToRig = true;
    browDown.phases.resize(phaseIndex + 1ul);
    browDown.phases[phaseIndex].joints = {dnac2::JointTransformationRad{},
                                          dnac2::JointTransformationRad{},
                                          dnac2::JointTransformationRad{},
                                          dnac2::JointTransformationRad{}};

    dnac2::RawExpression browUp{&memRes};
    browUp.name = "BrowUp";
    browUp.controlIndex = 2;
    browUp.exportedToRig = true;
    browUp.phases.resize(phaseIndex + 1ul);
    browUp.phases[phaseIndex].joints = {dnac2::JointTransformationRad{},
                                        dnac2::JointTransformationRad{},
                                        dnac2::JointTransformationRad{},
                                        dnac2::JointTransformationRad{}};

    dnac2::Vector<dnac2::RawExpression> expressions{skipped, browDown, browUp};
    dnac2::DNAExporter exporter{};
    exporter.setJointTranslationPruningThreshold(0.000001f);
    exporter.setJointRotationPruningThreshold(0.000001f);
    exporter.setJointScalePruningThreshold(0.000001f);
    exporter.exportExpressions(expressionCalculationData,
                               dnac2::ConstArrayView<dnac2::RawExpression>{expressions},
                               &rdfReader,
                               static_cast<dnac2::DNACalibDNAReaderImpl*>(output.get()));
    // Verify joints

    ASSERT_EQ(output->getJointGroupCount(), 2);

    const dnac2::Vector<std::uint16_t> jg0InputIndices = {0, 1, 2, 3};
    const dnac2::Vector<std::uint16_t> jg0OutputIndices = {};
    const dnac2::Vector<std::uint16_t> jg0JointIndices = {2, 1};
    const dnac2::Vector<std::uint16_t> jg0LODs = {0, 0};
    const dnac2::Vector<float> jg0Values = {};
    ASSERT_ELEMENTS_AND_SIZE_EQ(output->getJointGroupInputIndices(0), jg0InputIndices);
    ASSERT_ELEMENTS_AND_SIZE_EQ(output->getJointGroupOutputIndices(0), jg0OutputIndices);  // -V621 // -V654
    ASSERT_ELEMENTS_AND_SIZE_EQ(output->getJointGroupJointIndices(0), jg0JointIndices);
    ASSERT_ELEMENTS_AND_SIZE_EQ(output->getJointGroupLODs(0), jg0LODs);
    ASSERT_EQ(output->getJointGroupValues(0).size(), jg0Values.size());

    const dnac2::Vector<std::uint16_t> jg1InputIndices = {0, 2, 4, 5};
    const dnac2::Vector<std::uint16_t> jg1OutputIndices = {};
    const dnac2::Vector<std::uint16_t> jg1JointIndices = {3};
    const dnac2::Vector<std::uint16_t> jg1LODs = {0, 0};
    const dnac2::Vector<float> jg1Values = {};

    ASSERT_EQ(output->getJointGroupInputIndices(1).size(), jg1InputIndices.size());
    ASSERT_EQ(output->getJointGroupOutputIndices(1).size(), jg1OutputIndices.size());
    ASSERT_EQ(output->getJointGroupJointIndices(1).size(), jg1JointIndices.size());
    ASSERT_EQ(output->getJointGroupValues(1).size(), jg1Values.size());

    ASSERT_ELEMENTS_EQ(output->getJointGroupInputIndices(1), jg1InputIndices, jg1InputIndices.size());
    ASSERT_EQ(output->getJointGroupOutputIndices(1).size(), jg1OutputIndices.size());
    ASSERT_ELEMENTS_EQ(output->getJointGroupJointIndices(1), jg1JointIndices, jg1JointIndices.size());
    ASSERT_ELEMENTS_EQ(output->getJointGroupLODs(1), jg1LODs, jg1LODs.size());
    ASSERT_EQ(output->getJointGroupValues(1).size(), jg1Values.size());
}

TEST_F(ExportTest, SomeJointDeltasAreZeros) {
    dnac2::DefaultMemoryResource memRes{};
    const std::uint16_t phaseIndex = 0;

    dnac2::ExpressionCalculationData expressionCalculationData{&memRes};

    dnac2::RawExpression skipped{&memRes};

    dnac2::RawExpression browDown{&memRes};
    browDown.name = "BrowDown";
    browDown.controlIndex = 1;
    browDown.exportedToRig = true;
    browDown.phases.resize(phaseIndex + 1ul);
    browDown.phases[phaseIndex].joints = {dnac2::JointTransformationRad{},
                                          dnac2::JointTransformationRad{dnac2::fvec3{0.0f, 0.0f, 0.0f},
                                                                        dnac2::rad3{-0.1_frad, -0.0000008_frad, -0.3_frad},
                                                                        dnac2::fvec3{0.2f, 0.00000045f, 0.6f}},
                                          dnac2::JointTransformationRad{dnac2::fvec3{0.4f, 0.5f, 0.6f},
                                                                        dnac2::rad3{-0.4_frad, -0.5_frad, -0.6_frad},
                                                                        dnac2::fvec3{}},
                                          dnac2::JointTransformationRad{dnac2::fvec3{0.7f, 0.8f, 0.9f},
                                                                        dnac2::rad3{-0.7_frad, -0.8_frad, -0.9_frad},
                                                                        dnac2::fvec3{}}};

    dnac2::RawExpression browUp{&memRes};
    browUp.name = "BrowUp";
    browUp.controlIndex = 2;
    browUp.exportedToRig = true;
    browUp.phases.resize(phaseIndex + 1ul);
    browUp.phases[phaseIndex].joints = {dnac2::JointTransformationRad{},
                                        dnac2::JointTransformationRad{dnac2::fvec3{0.0f, 0.0f, 0.0f},
                                                                      dnac2::rad3{0.15_frad, 0.0000005_frad, 0.35_frad},
                                                                      dnac2::fvec3{}},
                                        dnac2::JointTransformationRad{dnac2::fvec3{-0.45f, -0.55f, -0.65f},
                                                                      dnac2::rad3{0.45_frad, 0.55_frad, 0.65_frad},
                                                                      dnac2::fvec3{}},
                                        dnac2::JointTransformationRad{dnac2::fvec3{-0.75f, -0.85f, -0.0000009f},
                                                                      dnac2::rad3{0.75_frad, 0.85_frad, 0.95_frad},
                                                                      dnac2::fvec3{}}};

    dnac2::Vector<dnac2::RawExpression> expressions{skipped, browDown, browUp};
    dnac2::DNAExporter exporter{};
    exporter.setJointTranslationPruningThreshold(0.000001f);
    exporter.setJointRotationPruningThreshold(0.000001f);
    exporter.setJointScalePruningThreshold(0.000001f);
    exporter.exportExpressions(expressionCalculationData,
                               dnac2::ConstArrayView<dnac2::RawExpression>{expressions},
                               &rdfReader,
                               static_cast<dnac2::DNACalibDNAReaderImpl*>(output.get()));
    // Verify joints

    ASSERT_EQ(output->getJointGroupCount(), 2);

    const dnac2::Vector<std::uint16_t> jg0InputIndices = {0, 1, 2, 3};
    const dnac2::Vector<std::uint16_t> jg0OutputIndices = {18, 19, 20, 21, 22, 23, 12, 14, 15, 17};
    const dnac2::Vector<std::uint16_t> jg0JointIndices = {2, 1};
    const dnac2::Vector<std::uint16_t> jg0LODs = {10, 6};
    const dnac2::Vector<float> jg0Values = {0.0f,   0.4f,  -0.45f, 0.0f,  0.0f,  0.5f,  -0.55f, 0.0f,  0.0f,  0.6f,
                                            -0.65f, 0.0f,  0.0f,   -0.4f, 0.45f, 0.0f,  0.0f,   -0.5f, 0.55f, 0.0f,
                                            0.0f,   -0.6f, 0.65f,  0.0f,  0.0f,  -0.1f, 0.15f,  0.0f,  0.0f,  -0.3f,
                                            0.35f,  0.0f,  0.0f,   0.2f,  0.0f,  0.0f,  0.0f,   0.6f,  0.0f,  0.0f};
    ASSERT_ELEMENTS_AND_SIZE_EQ(output->getJointGroupInputIndices(0), jg0InputIndices);
    ASSERT_ELEMENTS_AND_SIZE_EQ(output->getJointGroupOutputIndices(0), jg0OutputIndices);
    ASSERT_ELEMENTS_AND_SIZE_EQ(output->getJointGroupJointIndices(0), jg0JointIndices);
    ASSERT_ELEMENTS_AND_SIZE_EQ(output->getJointGroupLODs(0), jg0LODs);
    ASSERT_ELEMENTS_NEAR(output->getJointGroupValues(0), jg0Values, jg0Values.size(), 0.0001f);

    const dnac2::Vector<std::uint16_t> jg1InputIndices = {0, 2, 4, 5};
    const dnac2::Vector<std::uint16_t> jg1OutputIndices = {27, 28, 30, 31, 32};
    const dnac2::Vector<std::uint16_t> jg1JointIndices = {3};
    const dnac2::Vector<std::uint16_t> jg1LODs = {5, 0};
    const dnac2::Vector<float> jg1Values = {0.0f, -0.75f, 0.0f, 0.0f,  0.0f, -0.85f, 0.0f, 0.0f,  0.0f, 0.75f,
                                            0.0f, 0.0f,   0.0f, 0.85f, 0.0f, 0.0f,   0.0f, 0.95f, 0.0f, 0.0f};

    ASSERT_EQ(output->getJointGroupInputIndices(1).size(), jg1InputIndices.size());
    ASSERT_EQ(output->getJointGroupOutputIndices(1).size(), jg1OutputIndices.size());
    ASSERT_EQ(output->getJointGroupJointIndices(1).size(), jg1JointIndices.size());
    ASSERT_EQ(output->getJointGroupValues(1).size(), jg1Values.size());

    ASSERT_ELEMENTS_EQ(output->getJointGroupInputIndices(1), jg1InputIndices, jg1InputIndices.size());
    ASSERT_ELEMENTS_EQ(output->getJointGroupOutputIndices(1), jg1OutputIndices, jg1OutputIndices.size());
    ASSERT_ELEMENTS_EQ(output->getJointGroupJointIndices(1), jg1JointIndices, jg1JointIndices.size());
    ASSERT_ELEMENTS_EQ(output->getJointGroupLODs(1), jg1LODs, jg1LODs.size());
    ASSERT_ELEMENTS_NEAR(output->getJointGroupValues(1), jg1Values, jg1Values.size(), 0.0001f);
}

}  // namespace dnac2
