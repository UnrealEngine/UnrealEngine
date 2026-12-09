// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "dnactests/Defs.h"

#include "dnacalib/DNACalib.h"
#include "dnacalib/TypeDefs.h"
#include "dnacalib/types/Aliases.h"
#include "dnacalib/types/Mesh.h"
#include "dnacalib/types/deformers/BlendShapeDeformer.h"

#include <array>
#include <cstdint>

namespace dnac2 {

namespace {

class BlendShapeDeformerTest : public ::testing::Test {

protected:
    void SetUp() override {
        blendShape0VertexIndices = {0u, 1u};
        blendShape0Deltas = {{0.2f, 0.4f, -0.2f}, {1.8f, 0.6f, 0.4f}};
        blendShape0Value = 0.5f;

        blendShape1VertexIndices = {0u, 1u, 2u};
        blendShape1Deltas = {{0.0f, 0.1f, 0.3f}, {0.0f, 0.1f, 0.3f}, {-0.5f, 0.2f, -0.5f}};
        blendShape1Value = 0.0f;

        mesh = {{{0.0f, 1.0f, 2.0f}, {0.3f, 0.6f, -0.1f}, {0.3f, -1.4f, 2.0f}}, &memRes};

        expectedDeformedMesh0 = {{{0.1f, 1.2f, 1.9f}, {1.2f, 0.9f, 0.1f}, {0.3f, -1.4f, 2.0f}}, &memRes};

        expectedDeformedMesh1 = {{{0.0f, 1.0f, 2.0f}, {0.3f, 0.6f, -0.1f}, {0.3f, -1.4f, 2.0f}}, &memRes};
    }

protected:
    dnac2::DefaultMemoryResource memRes;
    dnac2::Mesh mesh{&memRes};
    dnac2::Mesh expectedDeformedMesh0{&memRes};
    dnac2::Mesh expectedDeformedMesh1{&memRes};
    dnac2::Vector<std::uint32_t> blendShape0VertexIndices;
    dnac2::Vector<tdm::fvec3> blendShape0Deltas;
    dnac2::Vector<std::uint32_t> blendShape1VertexIndices;
    dnac2::Vector<tdm::fvec3> blendShape1Deltas;
    float blendShape0Value;
    float blendShape1Value;
};

}  // namespace

TEST_F(BlendShapeDeformerTest, Constructor) {
    dnac2::BlendShapeDeformer deformer{{}, {}, 0.0f};
    ASSERT_EQ(deformer.getBlendShapeMultiplier(), 0.0f);
}

TEST_F(BlendShapeDeformerTest, Deform) {
    dnac2::Mesh deformedMesh{mesh};
    dnac2::BlendShapeDeformer deformer0{dnac2::ConstArrayView<std::uint32_t>{blendShape0VertexIndices},
                                        dnac2::ConstArrayView<tdm::fvec3>{blendShape0Deltas},
                                        blendShape0Value};
    deformer0.deform(deformedMesh);
    ASSERT_EQ(deformedMesh.getVertexCount(), expectedDeformedMesh0.getVertexCount());
    for (std::uint32_t i = 0u; i < expectedDeformedMesh0.getVertexCount(); i++) {
        for (std::size_t j = 0; j < tdm::fvec3::dimensions(); j++) {
            ASSERT_NEAR(deformedMesh[i][j], expectedDeformedMesh0[i][j], 0.0001f);
        }
    }

    deformedMesh = {mesh};
    dnac2::BlendShapeDeformer deformer1{dnac2::ConstArrayView<std::uint32_t>{blendShape1VertexIndices},
                                        dnac2::ConstArrayView<tdm::fvec3>{blendShape1Deltas},
                                        blendShape1Value};
    deformer1.deform(deformedMesh);
    ASSERT_EQ(deformedMesh.getVertexCount(), expectedDeformedMesh1.getVertexCount());
    for (std::uint32_t i = 0u; i < expectedDeformedMesh1.getVertexCount(); i++) {
        for (std::size_t j = 0; j < tdm::fvec3::dimensions(); j++) {
            ASSERT_NEAR(deformedMesh[i][j], expectedDeformedMesh1[i][j], 0.0001f);
        }
    }
}

TEST_F(BlendShapeDeformerTest, InverseDeform) {
    dnac2::Mesh inverseDeformedMesh{expectedDeformedMesh0};
    dnac2::BlendShapeDeformer deformer0{dnac2::ConstArrayView<std::uint32_t>{blendShape0VertexIndices},
                                        dnac2::ConstArrayView<tdm::fvec3>{blendShape0Deltas},
                                        blendShape0Value};
    deformer0.inverseDeform(inverseDeformedMesh);
    ASSERT_EQ(inverseDeformedMesh.getVertexCount(), mesh.getVertexCount());
    for (std::uint32_t i = 0u; i < mesh.getVertexCount(); i++) {
        for (std::size_t j = 0; j < tdm::fvec3::dimensions(); j++) {
            ASSERT_NEAR(inverseDeformedMesh[i][j], mesh[i][j], 0.0001f);
        }
    }

    inverseDeformedMesh = {expectedDeformedMesh1};
    dnac2::BlendShapeDeformer deformer1{dnac2::ConstArrayView<std::uint32_t>{blendShape1VertexIndices},
                                        dnac2::ConstArrayView<tdm::fvec3>{blendShape1Deltas},
                                        blendShape1Value};
    deformer1.inverseDeform(inverseDeformedMesh);
    ASSERT_EQ(inverseDeformedMesh.getVertexCount(), mesh.getVertexCount());
    for (std::uint32_t i = 0u; i < mesh.getVertexCount(); i++) {
        for (std::size_t j = 0; j < tdm::fvec3::dimensions(); j++) {
            ASSERT_NEAR(inverseDeformedMesh[i][j], mesh[i][j], 0.0001f);
        }
    }
}

}  // namespace dnac2
