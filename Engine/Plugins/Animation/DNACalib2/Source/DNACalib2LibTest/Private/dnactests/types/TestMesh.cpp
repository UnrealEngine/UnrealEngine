// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#include "dnactests/Defs.h"

#include "dnacalib/DNACalib.h"
#include "dnacalib/TypeDefs.h"
#include "dnacalib/types/Mesh.h"

#include <cstdint>

namespace dnac2 {

namespace {

class MeshTest : public ::testing::Test {
protected:
    void SetUp() override {
        positionsA = {{{0.1f, 0.2f, 0.3f}, {0.4f, 0.5f, 0.6f}, {0.7f, 0.8f, 0.9f}}, &memRes};
        positionsB = {{{0.2f, 0.2f, 0.2f}, {0.3f, 0.3f, 0.3f}, {0.7f, 0.8f, 0.9f}}, &memRes};
        positionsDeltaBA = {{{-0.1f, 0.0f, 0.1f}, {0.1f, 0.2f, 0.3f}, {0.0f, 0.0f, 0.0f}}, &memRes};
    }

protected:
    pma::DefaultMemoryResource memRes;
    dnac2::Vector<tdm::fvec3> positionsA;
    dnac2::Vector<tdm::fvec3> positionsB;
    dnac2::Vector<tdm::fvec3> positionsDeltaBA;
};

}  // namespace

TEST_F(MeshTest, ConstructorAlloc) {

    dnac2::Mesh mesh{&memRes};
    ASSERT_EQ(mesh.getVertexCount(), 0u);
}

TEST_F(MeshTest, ConstructorVector) {
    dnac2::Mesh mesh{positionsA, &memRes};
    ASSERT_EQ(mesh.getVertexCount(), positionsA.size());
    for (std::uint32_t i = 0u; i < mesh.getVertexCount(); i++) {
        ASSERT_EQ(mesh[i], positionsA[i]);
    }
}

TEST_F(MeshTest, ConstructorMoveVector) {
    dnac2::Vector<tdm::fvec3> expectedPositions{positionsA};
    dnac2::Mesh mesh{std::move(positionsA)};
    ASSERT_EQ(mesh.getVertexCount(), expectedPositions.size());
    for (std::uint32_t i = 0u; i < mesh.getVertexCount(); i++) {
        ASSERT_EQ(mesh[i], expectedPositions[i]);
    }
}

TEST_F(MeshTest, ConstructorInitializerList) {
    dnac2::Vector<tdm::fvec3> expectedPositions{{{0.1f, 0.2f, 0.3f}, {0.4f, 0.5f, 0.6f}}, &memRes};
    dnac2::Mesh mesh{{{0.1f, 0.2f, 0.3f}, {0.4f, 0.5f, 0.6f}}, &memRes};
    ASSERT_EQ(mesh.getVertexCount(), expectedPositions.size());
    for (std::uint32_t i = 0u; i < mesh.getVertexCount(); i++) {
        ASSERT_EQ(mesh[i], expectedPositions[i]);
    }
}

TEST_F(MeshTest, ConstructorNAlloc) {
    std::uint32_t n = 15u;
    dnac2::Mesh mesh{n, &memRes};
    ASSERT_EQ(mesh.getVertexCount(), n);
    for (std::uint32_t i = 0u; i < mesh.getVertexCount(); i++) {
        ASSERT_EQ(mesh[i], tdm::fvec3{});
    }
}

TEST_F(MeshTest, Delta) {
    dnac2::Mesh meshA{positionsA, &memRes};
    dnac2::Mesh meshB{positionsB, &memRes};
    dnac2::Mesh deltaMesh{&memRes};
    meshB.delta(meshA, deltaMesh);
    ASSERT_EQ(deltaMesh.getVertexCount(), meshB.getVertexCount());
    for (std::uint32_t i = 0u; i < deltaMesh.getVertexCount(); i++) {
        for (std::size_t j = 0; j < tdm::fvec3::dimensions(); j++) {
            ASSERT_NEAR(deltaMesh[i][j], positionsDeltaBA[i][j], 0.0001f);
        }
    }
}

}  // namespace dnac2
