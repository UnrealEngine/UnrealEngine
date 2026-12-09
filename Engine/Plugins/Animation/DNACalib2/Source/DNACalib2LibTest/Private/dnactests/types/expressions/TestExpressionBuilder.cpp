// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "dnacalib/types/expressions/ExpressionBuilder.h"
#include "dnacalib/types/expressions/ExpressionUtils.h"
#include "dnactests/Defs.h"
#include "dnactests/types/expressions/readers/ReaderFixtures.h"

#ifdef _MSC_VER
    #pragma warning(disable : 4503)
#endif

namespace dnac2 {

namespace {

class ExpressionBuilderTest : public ::testing::Test {
protected:
    void SetUp() override {
        expressionstest::DNAReader fixtures;
        dnaReader = dnac2::makeScoped<dnac2::DNACalibDNAReader>(&fixtures);
        rdfReader = pma::makeScoped<expressionstest::RDFReader>(&memRes);
        builder = dnac2::makeScoped<dnac2::ExpressionBuilder>(rdfReader.get(), dnaReader.get(), &memRes);
    }

    void TearDown() override {
    }

    pma::AlignedMemoryResource memRes;
    pma::ScopedPtr<expressionstest::RDFReader> rdfReader;
    dnac2::ScopedPtr<dnac2::DNACalibDNAReader, dnac2::FactoryDestroy<dnac2::DNACalibDNAReader>> dnaReader;
    dnac2::ScopedPtr<dnac2::ExpressionBuilder> builder;
};

}  // namespace

TEST_F(ExpressionBuilderTest, BuildTransferOwnership) {
    const auto expressions1 = builder->build();
    ASSERT_NE(expressions1.size(), 0u);
    const auto expressions2 = builder->build();
    ASSERT_EQ(expressions2.size(), 0u);
}

TEST_F(ExpressionBuilderTest, MetaData) {
    builder->setMetaData();
    const auto expressions = builder->build();
    ASSERT_NE(expressions.size(), 0u);
    ASSERT_EQ(expressions.size(), rdfReader->getExpressionCount());
    for (std::uint16_t e = 0; e < static_cast<std::uint16_t>(expressions.size()); ++e) {
        // check expression metadata
        ASSERT_EQ(expressions[e].name, rdfReader->getExpressionName(e));
        ASSERT_EQ(expressions[e].controlIndex, rdfReader->getExpressionControlIndex(e));
        ASSERT_EQ(expressions[e].exportedToRig, rdfReader->getExpressionExportedToRig(e));
        ASSERT_EQ(expressions[e].affectedJoints.size(), rdfReader->getJointIndicesAffectedByExpression(e).size());
        ASSERT_ELEMENTS_EQ(expressions[e].affectedJoints,
                           rdfReader->getJointIndicesAffectedByExpression(e),
                           rdfReader->getJointIndicesAffectedByExpression(e).size());
    }
}

TEST_F(ExpressionBuilderTest, MeshIndices) {
    builder->setMeshIndices();
    const auto expressions = builder->build();
    ASSERT_NE(expressions.size(), 0u);
    ASSERT_EQ(expressions.size(), rdfReader->getExpressionCount());
    for (std::uint16_t e = 0; e < static_cast<std::uint16_t>(expressions.size()); ++e) {
        // check mesh indices
        ASSERT_NE(expressions[e].meshIndices.size(), 0u);
        ASSERT_EQ(expressions[e].meshIndices.size(), rdfReader->getExpressionMeshIndices(e).size());
        ASSERT_ELEMENTS_EQ(expressions[e].meshIndices,
                           rdfReader->getExpressionMeshIndices(e),
                           rdfReader->getExpressionMeshIndices(e).size());
    }
}

TEST_F(ExpressionBuilderTest, DeformationTypes) {
    builder->setDeformationTypes();
    const auto expressions = builder->build();
    ASSERT_NE(expressions.size(), 0u);
    ASSERT_EQ(expressions.size(), rdfReader->getExpressionCount());
    for (std::uint16_t e = 0; e < static_cast<std::uint16_t>(expressions.size()); ++e) {
        // check deformation types
        ASSERT_NE(expressions[e].deformationTypes.size(), 0u);
        ASSERT_EQ(expressions[e].deformationTypes.size(), rdfReader->getExpressionMeshDeformationTypes(e).size());
        ASSERT_ELEMENTS_EQ(expressions[e].deformationTypes,
                           rdfReader->getExpressionMeshDeformationTypes(e),
                           rdfReader->getExpressionMeshDeformationTypes(e).size());
    }
}

TEST_F(ExpressionBuilderTest, JointsAndCbs) {
    builder->setJointsAndCbs();
    const auto expressions = builder->build();
    ASSERT_NE(expressions.size(), 0u);
    ASSERT_EQ(expressions.size(), rdfReader->getExpressionCount());
    for (std::uint16_t e = 0; e < static_cast<std::uint16_t>(expressions.size()); ++e) {
        for (std::uint16_t p = 0; p < static_cast<std::uint16_t>(expressions[e].phases.size()); ++p) {
            // check joints
            ASSERT_NE(expressions[e].phases[p].joints.size(), 0u);
            ASSERT_EQ(expressions[e].phases[p].joints.size(), dnaReader->getJointCount());
            for (std::uint16_t j = 0u; j < static_cast<std::uint16_t>(expressions[e].phases[p].joints.size()); ++j) {
                ASSERT_NEAR(dnac2::deg{expressions[e].phases[p].joints[j].rotation[0]}.value,
                            expressionstest::expectedDeltaRotations[e][j][0],
                            0.001f);
                ASSERT_NEAR(dnac2::deg{expressions[e].phases[p].joints[j].rotation[1]}.value,
                            expressionstest::expectedDeltaRotations[e][j][1],
                            0.001f);
                ASSERT_NEAR(dnac2::deg{expressions[e].phases[p].joints[j].rotation[2]}.value,
                            expressionstest::expectedDeltaRotations[e][j][2],
                            0.001f);
                ASSERT_ELEMENTS_NEAR(expressions[e].phases[p].joints[j].translation,
                                     expressionstest::expectedDeltaTranslations[e][j],
                                     3u,
                                     0.001f);
                ASSERT_ELEMENTS_NEAR(expressions[e].phases[p].joints[j].scale,
                                     expressionstest::expectedDeltaScale[e][j],
                                     3u,
                                     0.001f);
            }

            // check cbs
            const auto meshIndices = rdfReader->getExpressionMeshIndices(e);
            ASSERT_EQ(expressions[e].phases[p].correctiveBlendShapes.size(), meshIndices.size());
            for (std::uint16_t m = 0; m < static_cast<std::uint16_t>(meshIndices.size()); ++m) {
                const auto bsName =
                    dnac2::getBlendShapeName(dnaReader->getMeshName(m),
                                             {rdfReader->getExpressionName(e).data(), rdfReader->getExpressionName(e).size()},
                                             &memRes);
                const auto bsChannelIndex =
                    dnac2::findBlendShapeChannelIndexByName({bsName.data(), bsName.size()}, dnaReader.get());
                if (bsChannelIndex == std::numeric_limits<std::uint16_t>::max()) {
                    continue;
                }
                const auto bsTargetIndex = dnac2::findBlendShapeTargetIndexByChannelIndex(m, bsChannelIndex, dnaReader.get());
                if (bsTargetIndex == std::numeric_limits<std::uint16_t>::max()) {
                    continue;
                }

                ASSERT_EQ(expressions[e].phases[p].correctiveBlendShapes[m].getDeltas().size(),
                          dnaReader->getBlendShapeTargetDeltaCount(meshIndices[m], bsTargetIndex));
                for (std::uint32_t vd = 0; vd < dnaReader->getBlendShapeTargetDeltaCount(meshIndices[m], bsTargetIndex); ++vd) {
                    ASSERT_EQ(expressions[e].phases[p].correctiveBlendShapes[m].getVertexIndices()[vd],
                              dnaReader->getBlendShapeTargetVertexIndices(meshIndices[m], bsTargetIndex)[vd]);
                    ASSERT_NEAR(expressions[e].phases[p].correctiveBlendShapes[m].getDeltas()[vd][0],
                                dnaReader->getBlendShapeTargetDeltaXs(meshIndices[m], bsTargetIndex)[vd],
                                0.001f);
                    ASSERT_NEAR(expressions[e].phases[p].correctiveBlendShapes[m].getDeltas()[vd][1],
                                dnaReader->getBlendShapeTargetDeltaYs(meshIndices[m], bsTargetIndex)[vd],
                                0.001f);
                    ASSERT_NEAR(expressions[e].phases[p].correctiveBlendShapes[m].getDeltas()[vd][2],
                                dnaReader->getBlendShapeTargetDeltaZs(meshIndices[m], bsTargetIndex)[vd],
                                0.001f);
                }
            }
        }
    }
}

}  // namespace dnac2
