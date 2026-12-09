// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#include "dnactests/Defs.h"

#include "dnacalib/DNACalib.h"
#include "dnacalib/TypeDefs.h"
#include "dnacalib/types/Aliases.h"
#include "dnacalib/types/Joint.h"
#include "dnacalib/types/Mesh.h"
#include "dnacalib/types/deformers/SkinWeightDeformer.h"
#include "dnacalib/utils/Algorithm.h"

#include <array>
#include <cstdint>

namespace dnac2 {

namespace {

class SkinWeightDeformerTest : public ::testing::Test {
protected:
    using joint_view_type = dnac2::ConstArrayView<dnac2::Joint>;
    using Influence = dnac2::SkinWeightDeformer::Influence;
    using influence_view_type = dnac2::ConstArrayView<dnac2::Vector<Influence>>;

protected:
    void SetUp() override {
        joints.resize(2u, dnac2::Joint{rotSeq, rotSigns, &memRes});
        joints[0] = {nullptr,
                     std::numeric_limits<std::uint16_t>::max(),
                     {0.1f, -0.1f, 0.1f},
                     {dnac2::rad{-0.2f}, dnac2::rad{0.2f}, dnac2::rad{0.2f}},
                     rotSeq,
                     rotSigns,
                     &memRes};
        joints[1] = {&joints[0],
                     0,
                     {0.0f, 0.0f, 0.0f},
                     {dnac2::rad{0.2f}, dnac2::rad{0.2f}, dnac2::rad{0.2f}},
                     rotSeq,
                     rotSigns,
                     &memRes};
        joints[0].setLocalPose({0.0f, 0.0f, 0.0f}, {dnac2::rad{0.0f}, dnac2::rad{0.0f}, dnac2::rad{0.0f}});
        joints[1].setLocalPose({1.0f, 2.0f, 3.0f}, {dnac2::rad{1.0f}, dnac2::rad{1.0f}, dnac2::rad{2.0f}}, {0.5f, 0.3f, 0.2f});
        skinWeights = {{{{0.5f, 0u}, {0.5f, 1u}}, {{1.0f, 0u}}, {{1.0f, 1u}}}, &memRes};
        mesh = {{{0.0f, 1.0f, 2.0f}, {0.3f, 0.6f, -0.1f}, {0.3f, -1.4f, 2.0f}}, &memRes};

        expectedDeformedMesh = {{{0.471708f, 2.11541f, 2.31766f}, {0.2f, 0.7f, -0.2f}, {1.66025f, 2.8886f, 2.37387f}}, &memRes};
    }

protected:
    dnac2::DefaultMemoryResource memRes;
    dnac2::Vector<dnac2::Joint> joints;
    dnac2::Matrix<Influence> skinWeights;
    dnac2::Mesh mesh{&memRes};
    dnac2::Mesh expectedDeformedMesh{&memRes};
    tdm::rot_seq rotSeq = tdm::rot_seq::xyz;
    tdm::rot_sign rotSigns = tdm::rot_sign{tdm::rot_dir::positive, tdm::rot_dir::positive, tdm::rot_dir::positive};
};

}  // namespace

TEST_F(SkinWeightDeformerTest, Constructor) {
    std::uint32_t n = 3u;
    dnac2::SkinWeightDeformer deformer{influence_view_type{skinWeights}, joint_view_type{joints}};

    ASSERT_EQ(deformer.getVertexCount(), n);

    for (std::uint32_t i = 0u; i < n; i++) {
        const auto& actualInfluences = deformer.getSkinWeights()[i];
        const auto& expectedInfluences = skinWeights[i];
        ASSERT_EQ(actualInfluences.size(), expectedInfluences.size());
        for (std::uint32_t j = 0u; j < static_cast<std::uint32_t>(actualInfluences.size()); j++) {
            ASSERT_EQ(actualInfluences[j].jointIndex, expectedInfluences[j].jointIndex);
            ASSERT_EQ(actualInfluences[j].weight, expectedInfluences[j].weight);
        }
    }
}

TEST_F(SkinWeightDeformerTest, Deform) {
    dnac2::SkinWeightDeformer deformer{influence_view_type{skinWeights}, joint_view_type{joints}};
    dnac2::Mesh deformedMesh{mesh, &memRes};
    deformer.deform(deformedMesh);
    ASSERT_EQ(deformedMesh.getVertexCount(), expectedDeformedMesh.getVertexCount());
    for (std::uint32_t i = 0u; i < expectedDeformedMesh.getVertexCount(); i++) {
        for (std::size_t j = 0; j < 3u; j++) {
            ASSERT_NEAR(deformedMesh[i][j], expectedDeformedMesh[i][j], 0.0001f);
        }
    }
}

TEST_F(SkinWeightDeformerTest, InverseDeform) {
    dnac2::SkinWeightDeformer deformer{influence_view_type{skinWeights}, joint_view_type{joints}};
    dnac2::Mesh inverseDeformedMesh{expectedDeformedMesh, &memRes};
    deformer.inverseDeform(inverseDeformedMesh);

    ASSERT_EQ(inverseDeformedMesh.getVertexCount(), mesh.getVertexCount());
    for (std::uint32_t i = 0u; i < expectedDeformedMesh.getVertexCount(); i++) {
        for (std::size_t j = 0; j < 3u; j++) {
            ASSERT_NEAR(inverseDeformedMesh[i][j], mesh[i][j], 0.0001f);
        }
    }
}

}  // namespace dnac2
