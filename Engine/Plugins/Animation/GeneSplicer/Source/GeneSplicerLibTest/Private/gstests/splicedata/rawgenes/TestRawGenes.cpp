// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "gstests/splicedata/rawgenes/TestRawGenes.h"

#include "gstests/Assertions.h"
#include "gstests/Defs.h"

#include "genesplicer/CalculationType.h"
#include "genesplicer/neutraljointsplicer/JointAttribute.h"
#include "genesplicer/splicedata/GenePool.h"
#include "genesplicer/splicedata/genepool/GenePoolImpl.h"
#include "genesplicer/splicedata/rawgenes/RawGenes.h"

#ifdef _MSC_VER
    #pragma warning(push)
    #pragma warning(disable : 4365)
#endif
#include <array>
#include <cstdint>
#include <random>
#ifdef _MSC_VER
    #pragma warning(pop)
#endif

#ifdef _MSC_VER
    #pragma warning(push)
    #pragma warning(disable : 6326)
#endif

namespace gs4 {

TEST_F(TestRawGenes, Constructor) {
    RawGenes rawGenes{&memRes};
    std::random_device rd;
    std::mt19937 mt(rd());
    std::uniform_int_distribution<std::uint16_t> rand{};
    ASSERT_EQ(0u, rawGenes.getMeshCount());
    ASSERT_EQ(0u, rawGenes.getJointCount());
    ASSERT_EQ(0u, rawGenes.getVertexCount(rand(mt)));
    ASSERT_EQ(0u, rawGenes.getSkinWeightsCount(rand(mt)));
    ASSERT_EQ(0u, rawGenes.getNeutralMeshes().size());
    ASSERT_EQ(0u, rawGenes.getJointGroups().size());
    ASSERT_EQ(0u, rawGenes.getBlendShapeTargets().size());
    ASSERT_EQ(0u, rawGenes.getNeutralJoints(JointAttribute::Translation).size());
    ASSERT_EQ(0u, rawGenes.getNeutralJoints(JointAttribute::Rotation).size());
    ASSERT_EQ(0u, rawGenes.getSkinWeights().size());
}

// A mesh at the uint16 boundary. RawGenes hands its per-mesh counts to the splicers' pool predicates, which compare
// them against the pool's; a count truncated to uint16 makes every matching pool look mismatched and skips the mesh.
class LargeMeshReader : public FixtureReader {
public:
    static constexpr std::uint32_t vertexCount = 65536u;

    LargeMeshReader() :
        FixtureReader{static_cast<std::uint16_t>(FixtureReader::archetype)},
        positions(vertexCount, 0.0f) {
    }

    std::uint16_t getMeshCount() const override {
        return 1u;
    }

    std::uint32_t getVertexPositionCount(std::uint16_t) const override {
        return vertexCount;
    }

    ConstArrayView<float> getVertexPositionXs(std::uint16_t) const override {
        return {positions.data(), positions.size()};
    }

    ConstArrayView<float> getVertexPositionYs(std::uint16_t) const override {
        return {positions.data(), positions.size()};
    }

    ConstArrayView<float> getVertexPositionZs(std::uint16_t) const override {
        return {positions.data(), positions.size()};
    }

    std::uint16_t getBlendShapeTargetCount(std::uint16_t) const override {
        return 0u;
    }

    std::uint32_t getSkinWeightsCount(std::uint16_t) const override {
        return vertexCount;
    }

    ConstArrayView<std::uint16_t> getSkinWeightsJointIndices(std::uint16_t, std::uint32_t) const override {
        return {jointIndex.data(), jointIndex.size()};
    }

    ConstArrayView<float> getSkinWeightsValues(std::uint16_t, std::uint32_t) const override {
        return {weight.data(), weight.size()};
    }

private:
    Vector<float> positions;
    std::array<std::uint16_t, 1u> jointIndex{{0u}};
    std::array<float, 1u> weight{{1.0f}};
};

// ODR-used by the assertions below; C++11 still needs the out-of-class definition.
constexpr std::uint32_t LargeMeshReader::vertexCount;

TEST_F(TestRawGenes, LargeMeshCountsKeepFullWidth) {
    LargeMeshReader reader;
    RawGenes rawGenes{&memRes};
    rawGenes.set(&reader);
    EXPECT_EQ(rawGenes.getVertexCount(0u), LargeMeshReader::vertexCount);
    EXPECT_EQ(rawGenes.getSkinWeightsCount(0u), LargeMeshReader::vertexCount);
}

TEST_F(TestRawGenes, IntegrationRawGenes) {
    RawGenes rawGenes{&memRes};
    rawGenes.set(arch.get());
    assertRawGenes(rawGenes, rawGenesArch.get());
}

TEST_F(TestRawGenes, IntegrationAccustomize) {
    RawGenes rawGenes{&memRes};
    rawGenes.set(arch.get());
    Vector<const Reader*> dnas{dna0.get(), dna1.get()};
    GenePoolImpl genePool{dna0.get(), {dnas.data(), dnas.size()}, gs4::GenePoolMask::All, &memRes};

    rawGenes.accustomize(&genePool);
    assertRawGenes(rawGenes, accustomedArch.get());
}

}  // namespace gs4

#ifdef _MSC_VER
    #pragma warning(pop)
#endif
