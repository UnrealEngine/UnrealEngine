// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "dnactests/Defs.h"

#include "dnacalib/DNACalib.h"
#include "dnacalib/TypeDefs.h"
#include "dnacalib/types/CorrectiveBlendShape.h"

#include <cstdint>

namespace dnac2 {

namespace {

class CorrectiveBlendShapeTest : public ::testing::Test {
protected:
    void SetUp() override {
        deltasA = {{{0.1f, 0.2f, 0.3f}, {0.4f, 0.5f, 0.6f}, {0.5f, 0.5f, 0.5f}}, &memRes};
        vertexIndicesA = {{0u, 1u, 2u}, &memRes};
        deltasB = {{{0.4f, 0.4f, 0.4f}, {1.0f, 1.0f, 1.0f}}, &memRes};
        vertexIndicesB = {{1u, 3u}, &memRes};
        meshVertexCount = 4u;
    }

protected:
    pma::DefaultMemoryResource memRes;
    dnac2::Vector<tdm::fvec3> deltasA;
    dnac2::Vector<std::uint32_t> vertexIndicesA;
    dnac2::Vector<tdm::fvec3> deltasB;
    dnac2::Vector<std::uint32_t> vertexIndicesB;
    std::uint32_t meshVertexCount;
};

}  // namespace

TEST_F(CorrectiveBlendShapeTest, Constructor1) {
    dnac2::CorrectiveBlendShape cbs{meshVertexCount, &memRes};
    ASSERT_EQ(cbs.getMeshVertexCount(), meshVertexCount);
    ASSERT_EQ(cbs.isSparse(), true);
    ASSERT_EQ(cbs.getVertexIndices().size(), 0u);
    ASSERT_EQ(cbs.getDeltas().size(), 0u);
}

TEST_F(CorrectiveBlendShapeTest, Constructor2) {
    dnac2::CorrectiveBlendShape cbs{dnac2::ConstArrayView<std::uint32_t>{vertexIndicesA},
                                    dnac2::ConstArrayView<tdm::fvec3>{deltasA},
                                    meshVertexCount,
                                    &memRes};
    ASSERT_EQ(cbs.getMeshVertexCount(), meshVertexCount);
    ASSERT_EQ(cbs.isSparse(), true);
    ASSERT_ELEMENTS_AND_SIZE_EQ(cbs.getVertexIndices(), vertexIndicesA);
    ASSERT_ELEMENTS_AND_SIZE_EQ(cbs.getDeltas(), deltasA);
}

TEST_F(CorrectiveBlendShapeTest, Sparsify) {
    dnac2::Vector<std::uint32_t> vertexIndices{0u, 1u, 2u, 3u};
    dnac2::Vector<tdm::fvec3> deltas{{}, {0.5f, 0.5f, 0.5f}, {}, {0.7f, 0.7f, 0.7f}};
    dnac2::CorrectiveBlendShape cbs{dnac2::ConstArrayView<std::uint32_t>{vertexIndices},
                                    dnac2::ConstArrayView<tdm::fvec3>{deltas},
                                    meshVertexCount,
                                    &memRes};
    ASSERT_EQ(cbs.isDense(), true);
    cbs.sparsify();
    ASSERT_EQ(cbs.isSparse(), true);
    ASSERT_EQ(cbs.isDense(), false);

    dnac2::Vector<std::uint32_t> expectedVertexIndices{1u, 3u};
    dnac2::Vector<tdm::fvec3> expectedDeltas{{0.5f, 0.5f, 0.5f}, {0.7f, 0.7f, 0.7f}};
    ASSERT_ELEMENTS_AND_SIZE_EQ(cbs.getVertexIndices(), expectedVertexIndices);
    ASSERT_ELEMENTS_AND_SIZE_EQ(cbs.getDeltas(), expectedDeltas);
}

TEST_F(CorrectiveBlendShapeTest, Densify) {
    dnac2::CorrectiveBlendShape cbs{meshVertexCount, &memRes};
    cbs.densify();
    ASSERT_EQ(cbs.isSparse(), false);
    ASSERT_EQ(cbs.isDense(), true);
    dnac2::Vector<std::uint32_t> expectedVertexIndices{0u, 1u, 2u, 3u};
    dnac2::Vector<tdm::fvec3> expectedDeltas{{}, {}, {}, {}};
    ASSERT_ELEMENTS_AND_SIZE_EQ(cbs.getVertexIndices(), expectedVertexIndices);
    ASSERT_ELEMENTS_AND_SIZE_EQ(cbs.getDeltas(), expectedDeltas);
}

TEST_F(CorrectiveBlendShapeTest, Clear) {
    dnac2::CorrectiveBlendShape cbs{dnac2::ConstArrayView<std::uint32_t>{vertexIndicesA},
                                    dnac2::ConstArrayView<tdm::fvec3>{deltasA},
                                    meshVertexCount,
                                    &memRes};
    cbs.clear();
    ASSERT_EQ(cbs.getDeltas().size(), 0u);
    ASSERT_EQ(cbs.getVertexIndices().size(), 0u);
}

TEST_F(CorrectiveBlendShapeTest, AddWeighted) {
    dnac2::CorrectiveBlendShape cbsA{dnac2::ConstArrayView<std::uint32_t>{vertexIndicesA},
                                     dnac2::ConstArrayView<tdm::fvec3>{deltasA},
                                     meshVertexCount,
                                     &memRes};

    dnac2::CorrectiveBlendShape cbsB{dnac2::ConstArrayView<std::uint32_t>{vertexIndicesB},
                                     dnac2::ConstArrayView<tdm::fvec3>{deltasB},
                                     meshVertexCount,
                                     &memRes};
    cbsA.addWeighted(cbsB, 0.5f);

    dnac2::Vector<tdm::fvec3> expectedDeltas{{{0.1f, 0.2f, 0.3f}, {0.6f, 0.7f, 0.8f}, {0.5f, 0.5f, 0.5f}, {0.5f, 0.5f, 0.5f}},
                                             &memRes};
    dnac2::Vector<std::uint16_t> expectedVertexIndices{{0u, 1u, 2u, 3u}, &memRes};

    ASSERT_ELEMENTS_AND_SIZE_EQ(cbsA.getVertexIndices(), expectedVertexIndices);
    ASSERT_ELEMENTS_AND_SIZE_EQ(cbsA.getDeltas(), expectedDeltas);
}

}  // namespace dnac2
