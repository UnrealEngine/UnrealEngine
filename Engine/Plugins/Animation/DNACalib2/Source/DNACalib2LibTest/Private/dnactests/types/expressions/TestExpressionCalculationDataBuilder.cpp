// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "dnacalib/types/expressions/ExpressionCalculationDataBuilder.h"
#include "dnactests/Defs.h"
#include "dnactests/types/expressions/readers/ReaderFixtures.h"

#include "dnacalib/utils/Algorithm.h"

#ifdef _MSC_VER
    #pragma warning(disable : 4503)
#endif

namespace dnac2 {

namespace {

class ExpressionCalculationDataBuilderTest : public ::testing::Test {
protected:
    void SetUp() override {
        ecdtest::DNAReader fixtures;
        dnaReader = dnac2::makeScoped<dnac2::DNACalibDNAReader>(&fixtures);
        rdfReader = pma::makeScoped<ecdtest::RDFReader>(&memRes);
        builder = dnac2::makeScoped<dnac2::ExpressionCalculationDataBuilder>(rdfReader.get(), dnaReader.get(), &memRes);
    }

    void TearDown() override {
    }

    pma::DefaultMemoryResource memRes;
    pma::ScopedPtr<ecdtest::RDFReader> rdfReader;
    dnac2::ScopedPtr<dnac2::DNACalibDNAReader, dnac2::FactoryDestroy<dnac2::DNACalibDNAReader>> dnaReader;
    dnac2::ScopedPtr<dnac2::ExpressionCalculationDataBuilder> builder;
    tdm::rot_seq rotSeq = tdm::rot_seq::xyz;
    tdm::rot_sign rotSigns = tdm::rot_sign{tdm::rot_dir::positive, tdm::rot_dir::positive, tdm::rot_dir::positive};
};

}  // namespace

TEST_F(ExpressionCalculationDataBuilderTest, BuildTransferOwnership) {
    builder->setNeutralMeshes();
    const auto ecd1 = builder->build();
    ASSERT_NE(ecd1.neutralMeshes.size(), 0u);
    const auto ecd2 = builder->build();
    ASSERT_EQ(ecd2.neutralMeshes.size(), 0u);
}

TEST_F(ExpressionCalculationDataBuilderTest, NeutralMeshes) {
    builder->setNeutralMeshes();
    const auto ecd = builder->build();

    const auto& neutralMeshes = ecd.neutralMeshes.back().data;
    ASSERT_NE(neutralMeshes.size(), 0u);
    ASSERT_EQ(neutralMeshes.size(), dnaReader->getMeshCount());
    const std::uint16_t m = 0;
    ASSERT_EQ(neutralMeshes[0].getVertexCount(), dnaReader->getVertexPositionCount(m));
    for (std::uint32_t v = 0; v < dnaReader->getVertexPositionCount(m); ++v) {
        ASSERT_NEAR(neutralMeshes[m][v][0], dnaReader->getVertexPosition(m, v).x, 0.001f);
        ASSERT_NEAR(neutralMeshes[m][v][1], dnaReader->getVertexPosition(m, v).y, 0.001f);
        ASSERT_NEAR(neutralMeshes[m][v][2], dnaReader->getVertexPosition(m, v).z, 0.001f);
    }
}

TEST_F(ExpressionCalculationDataBuilderTest, NeutralJoints) {
    builder->setNeutralJoints();
    const auto ecd = builder->build();

    auto& neutralJoints = ecd.neutralJoints.back().data;
    ASSERT_NE(neutralJoints.size(), 0u);
    ASSERT_EQ(neutralJoints.size(), dnaReader->getJointCount());

    const auto& t0 = dnaReader->getNeutralJointTranslation(0);
    const auto& r0 = dnaReader->getNeutralJointRotation(0);
    dnac2::fmat4 expected{dnac2::getTransformationMatrix(
        {t0.x, t0.y, t0.z},
        dnac2::rad3{dnac2::rad{dnac2::deg{r0.x}}, dnac2::rad{dnac2::deg{r0.y}}, dnac2::rad{dnac2::deg{r0.z}}},
        rotSeq,
        rotSigns)};
    ASSERT_EQ(neutralJoints[0].getBindPose(), expected);

    const auto& t1 = dnaReader->getNeutralJointTranslation(1);
    const auto& r1 = dnaReader->getNeutralJointRotation(1);
    const auto& parent = dnac2::getTransformationMatrix(
        {t0.x, t0.y, t0.z},
        dnac2::rad3{dnac2::rad{dnac2::deg{r0.x}}, dnac2::rad{dnac2::deg{r0.y}}, dnac2::rad{dnac2::deg{r0.z}}},
        rotSeq,
        rotSigns);
    expected = dnac2::getTransformationMatrix(
                   {t1.x, t1.y, t1.z},
                   dnac2::rad3{dnac2::rad{dnac2::deg{r1.x}}, dnac2::rad{dnac2::deg{r1.y}}, dnac2::rad{dnac2::deg{r1.z}}},
                   rotSeq,
                   rotSigns) *
               parent;
    ASSERT_EQ(neutralJoints[1].getBindPose(), expected);
}

TEST_F(ExpressionCalculationDataBuilderTest, SkinWeights) {
    builder->setSkinWeights();
    const auto ecd = builder->build();

    const auto& skinWeights = ecd.skinWeights.back().data;
    const std::uint16_t m = 0;
    ASSERT_NE(skinWeights[m].size(), 0u);
    ASSERT_EQ(skinWeights[m].size(), dnaReader->getSkinWeightsCount(m));
    for (std::uint16_t v = 0; v < dnaReader->getSkinWeightsCount(m); ++v) {
        for (std::size_t i = 0; i < dnaReader->getSkinWeightsValues(m, v).size(); ++i) {
            ASSERT_NEAR(skinWeights[m][v][i].weight, dnaReader->getSkinWeightsValues(m, v)[i], 0.001f);
            ASSERT_EQ(skinWeights[m][v][i].jointIndex, dnaReader->getSkinWeightsJointIndices(m, v)[i]);
        }
    }
}

TEST_F(ExpressionCalculationDataBuilderTest, SplitMaps) {
    builder->setSplitMaps();
    const auto ecd = builder->build();

    ASSERT_NE(ecd.splitMaps.size(), 0u);
    ASSERT_EQ(ecd.splitMaps.size(), rdfReader->getSplitMapCount());
    for (std::uint16_t sm = 0; sm < rdfReader->getSplitMapCount(); ++sm) {
        ASSERT_EQ(ecd.splitMaps[sm].meshIndex, rdfReader->getSplitMapMeshIndex(sm));
        ASSERT_EQ(ecd.splitMaps[sm].weights.size(), rdfReader->getSplitMapWeights(sm).size());
        ASSERT_ELEMENTS_NEAR(ecd.splitMaps[sm].weights,
                             rdfReader->getSplitMapWeights(sm),
                             rdfReader->getSplitMapWeights(sm).size(),
                             0.001f);
    }
}

TEST_F(ExpressionCalculationDataBuilderTest, SplitJoints) {
    builder->setSplitJoints();
    const auto ecd = builder->build();

    ASSERT_NE(ecd.splitJoints.size(), 0u);
    ASSERT_EQ(ecd.splitJoints.size(), rdfReader->getSplitJointsCount());
    for (std::uint16_t sj = 0; sj < rdfReader->getSplitJointsCount(); ++sj) {
        ASSERT_EQ(ecd.splitJoints[sj].jointGroupIndex, rdfReader->getSplitJointsJointGroupIndex(sj));
        ASSERT_NEAR(ecd.splitJoints[sj].multiplier, rdfReader->getSplitJointsMultiplier(sj), 0.001f);
        ASSERT_NEAR(dnac2::deg{ecd.splitJoints[sj].rotation[0]}.value, rdfReader->getSplitJointsRotation(sj).x, 0.001f);
        ASSERT_NEAR(dnac2::deg{ecd.splitJoints[sj].rotation[1]}.value, rdfReader->getSplitJointsRotation(sj).y, 0.001f);
        ASSERT_NEAR(dnac2::deg{ecd.splitJoints[sj].rotation[2]}.value, rdfReader->getSplitJointsRotation(sj).z, 0.001f);
    }
}

namespace {

class RadiansRDFReader : public ecdtest::RDFReader {
public:
    using ecdtest::RDFReader::RDFReader;

    rdf::RotationUnit getRotationUnit() const override {
        return rdf::RotationUnit::radians;
    }
};

}  // namespace

TEST_F(ExpressionCalculationDataBuilderTest, SplitJointsUseRDFRotationUnit) {
    auto radiansRDFReader = pma::makeScoped<RadiansRDFReader>(&memRes);
    auto radiansBuilder =
        dnac2::makeScoped<dnac2::ExpressionCalculationDataBuilder>(radiansRDFReader.get(), dnaReader.get(), &memRes);
    radiansBuilder->setSplitJoints();
    const auto ecd = radiansBuilder->build();

    ASSERT_NE(ecd.splitJoints.size(), 0u);
    ASSERT_EQ(ecd.splitJoints.size(), radiansRDFReader->getSplitJointsCount());
    for (std::uint16_t sj = 0; sj < radiansRDFReader->getSplitJointsCount(); ++sj) {
        ASSERT_NEAR(ecd.splitJoints[sj].rotation[0].value, radiansRDFReader->getSplitJointsRotation(sj).x, 0.001f);
        ASSERT_NEAR(ecd.splitJoints[sj].rotation[1].value, radiansRDFReader->getSplitJointsRotation(sj).y, 0.001f);
        ASSERT_NEAR(ecd.splitJoints[sj].rotation[2].value, radiansRDFReader->getSplitJointsRotation(sj).z, 0.001f);
    }
}

TEST_F(ExpressionCalculationDataBuilderTest, JointGroups) {
    builder->setJointGroups();
    const auto ecd = builder->build();

    ASSERT_NE(ecd.jointGroups.size(), 0u);
    ASSERT_EQ(ecd.jointGroups.size(), rdfReader->getJointGroupCount());
    for (std::uint16_t jg = 0; jg < rdfReader->getJointGroupCount(); ++jg) {
        ASSERT_EQ(ecd.jointGroups[jg].size(), rdfReader->getJointGroupJointIndices(jg).size());
        ASSERT_ELEMENTS_NEAR(ecd.jointGroups[jg],
                             rdfReader->getJointGroupJointIndices(jg),
                             rdfReader->getJointGroupJointIndices(jg).size(),
                             0.001f);
    }
}

}  // namespace dnac2
