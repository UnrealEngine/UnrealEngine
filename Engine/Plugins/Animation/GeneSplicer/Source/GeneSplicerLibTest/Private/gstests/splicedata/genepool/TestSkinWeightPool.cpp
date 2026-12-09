// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "gstests/Assertions.h"
#include "gstests/splicedata/genepool/TestPool.h"

#include "genesplicer/splicedata/genepool/SkinWeightPool.h"

namespace gs4 {

using TestSkinWeightPool = TestPool;

TEST_F(TestSkinWeightPool, JointIndices) {
    auto skinWeightsPool = SkinWeightPool{ConstArrayView<const dna::Reader*>{readers}, &memRes};
    const auto& indices = skinWeightsPool.getJointIndices();
    const auto& expectedIndices = canonical::expectedSWPoolJointIndices;
    assertSkinWeightPoolJointIndices(indices, expectedIndices);
}

TEST_F(TestSkinWeightPool, Weights) {
    auto skinWeightsPool = SkinWeightPool{ConstArrayView<const dna::Reader*>{readers}, &memRes};
    const auto& weights = skinWeightsPool.getWeights();
    const auto& expectedWeights = canonical::expectedSWPoolWeights;
    assertSkinWeightPoolValues(weights, expectedWeights);
}

class WideSkinWeightReader : public FixtureReader {
public:
    WideSkinWeightReader(std::uint16_t firstJoint, std::size_t count) :
        FixtureReader{0u},
        indices(count),
        values(count, 1.0f) {
        for (std::size_t i = 0u; i < count; ++i) {
            indices[i] = static_cast<std::uint16_t>((firstJoint + i) % 256u);
        }
    }

    std::uint16_t getJointCount() const override {
        return 256u;
    }

    std::uint16_t getMeshCount() const override {
        return 1u;
    }

    std::uint32_t getSkinWeightsCount(std::uint16_t) const override {
        return 1u;
    }

    std::uint16_t getMaximumInfluencePerVertex(std::uint16_t) const override {
        return 256u;
    }

    ConstArrayView<std::uint16_t> getSkinWeightsJointIndices(std::uint16_t, std::uint32_t) const override {
        return {indices.data(), indices.size()};
    }

    ConstArrayView<float> getSkinWeightsValues(std::uint16_t, std::uint32_t) const override {
        return {values.data(), values.size()};
    }

private:
    Vector<std::uint16_t> indices;
    Vector<float> values;
};

TEST_F(TestSkinWeightPool, MoreThan255Influences) {
    WideSkinWeightReader reader{0u, 256u};
    const dna::Reader* dnas[] = {&reader};
    SkinWeightPool pool{{dnas, 1u}, &memRes};
    ASSERT_TRUE(pool.isValid(256u, 1u));
    const auto& block = pool.getWeights()[0u][0u];
    ASSERT_EQ(block.columnCount(), 256u);
    for (std::uint16_t i = 0u; i < 256u; ++i) {
        EXPECT_EQ(block[0u][i][0u], 1.0f);
    }
}

TEST_F(TestSkinWeightPool, MergedInfluencesExceed255) {
    WideSkinWeightReader first{0u, 128u};
    WideSkinWeightReader second{128u, 128u};
    const dna::Reader* dnas[] = {&first, &second};
    SkinWeightPool pool{{dnas, 2u}, &memRes};
    ASSERT_TRUE(pool.isValid(256u, 2u));
    const auto& block = pool.getWeights()[0u][0u];
    ASSERT_EQ(block.columnCount(), 256u);
    for (std::uint16_t i = 0u; i < 256u; ++i) {
        EXPECT_EQ(block[0u][i][0u], i < 128u ? 1.0f : 0.0f);
        EXPECT_EQ(block[1u][i][0u], i < 128u ? 0.0f : 1.0f);
    }
}

TEST_F(TestSkinWeightPool, RepeatedInfluencesExceed65535) {
    WideSkinWeightReader reader{0u, 65536u};
    const dna::Reader* dnas[] = {&reader};
    SkinWeightPool pool{{dnas, 1u}, &memRes};
    ASSERT_TRUE(pool.isValid(256u, 1u));
    const auto& block = pool.getWeights()[0u][0u];
    ASSERT_EQ(block.columnCount(), 256u);
    for (std::uint16_t i = 0u; i < 256u; ++i) {
        EXPECT_EQ(block[0u][i][0u], 1.0f);
    }
}

}  // namespace gs4
