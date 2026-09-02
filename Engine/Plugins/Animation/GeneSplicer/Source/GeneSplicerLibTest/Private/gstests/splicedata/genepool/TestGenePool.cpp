// Copyright Epic Games, Inc. All Rights Reserved.

#include "gstests/Assertions.h"
#include "gstests/splicedata/genepool/TestPool.h"

#include "genesplicer/CalculationType.h"
#include "genesplicer/splicedata/GenePool.h"
#include "genesplicer/splicedata/genepool/GenePoolImpl.h"
#include "genesplicer/splicedata/genepool/NullGenePoolImpl.h"
#include "genesplicer/types/Aliases.h"
#include "genesplicer/types/PImplExtractor.h"

#ifdef _MSC_VER
    #pragma warning(push)
    #pragma warning(disable : 4365 4987)
#endif
#include <algorithm>
#include <array>
#include <cstdint>
#include <iterator>
#include <memory>
#include <vector>
#ifdef _MSC_VER
    #pragma warning(pop)
#endif

#ifdef _MSC_VER
    #pragma warning(push)
    #pragma warning(disable : 6326)
#endif

namespace gs4 {

namespace {

// Minimal self-compatible DNA reader whose arrays all satisfy dnaDataValid (getJointCount() is 3). The crafted readers
// below derive from it and break exactly one invariant, so each test isolates a single validation branch.
class SelfConsistentReader : public dna::MockedReader {
public:
    std::uint16_t getMeshCount() const override {
        return 1u;
    }

    std::uint32_t getVertexPositionCount(std::uint16_t /*unused*/) const override {
        return 4u;
    }

    ConstArrayView<float> getVertexPositionXs(std::uint16_t /*unused*/) const override {
        return {positions.data(), positions.size()};
    }

    ConstArrayView<float> getVertexPositionYs(std::uint16_t /*unused*/) const override {
        return {positions.data(), positions.size()};
    }

    ConstArrayView<float> getVertexPositionZs(std::uint16_t /*unused*/) const override {
        return {positions.data(), positions.size()};
    }

    std::uint16_t getBlendShapeTargetCount(std::uint16_t /*unused*/) const override {
        return 1u;
    }

    ArrayView<const std::uint32_t> getBlendShapeTargetVertexIndices(std::uint16_t /*unused*/,
                                                                    std::uint16_t /*unused*/) const override {
        return {blendShapeVertexIndices.data(), blendShapeVertexIndices.size()};
    }

    ConstArrayView<float> getBlendShapeTargetDeltaXs(std::uint16_t /*unused*/, std::uint16_t /*unused*/) const override {
        return {blendShapeDeltas.data(), blendShapeDeltas.size()};
    }

    ConstArrayView<float> getBlendShapeTargetDeltaYs(std::uint16_t /*unused*/, std::uint16_t /*unused*/) const override {
        return {blendShapeDeltas.data(), blendShapeDeltas.size()};
    }

    ConstArrayView<float> getBlendShapeTargetDeltaZs(std::uint16_t /*unused*/, std::uint16_t /*unused*/) const override {
        return {blendShapeDeltas.data(), blendShapeDeltas.size()};
    }

    std::uint32_t getSkinWeightsCount(std::uint16_t /*unused*/) const override {
        return 1u;
    }

    std::uint16_t getMaximumInfluencePerVertex(std::uint16_t /*unused*/) const override {
        return 1u;
    }

    ArrayView<const std::uint16_t> getSkinWeightsJointIndices(std::uint16_t /*unused*/, std::uint32_t /*unused*/) const override {
        return {skinWeightsJointIndices.data(), skinWeightsJointIndices.size()};
    }

    ConstArrayView<float> getSkinWeightsValues(std::uint16_t /*unused*/, std::uint32_t /*unused*/) const override {
        return {skinWeightsValues.data(), skinWeightsValues.size()};
    }

    ConstArrayView<float> getNeutralJointTranslationXs() const override {
        return {neutralJoints.data(), neutralJoints.size()};
    }

    ConstArrayView<float> getNeutralJointTranslationYs() const override {
        return {neutralJoints.data(), neutralJoints.size()};
    }

    ConstArrayView<float> getNeutralJointTranslationZs() const override {
        return {neutralJoints.data(), neutralJoints.size()};
    }

    ConstArrayView<float> getNeutralJointRotationXs() const override {
        return {neutralJoints.data(), neutralJoints.size()};
    }

    ConstArrayView<float> getNeutralJointRotationYs() const override {
        return {neutralJoints.data(), neutralJoints.size()};
    }

    ConstArrayView<float> getNeutralJointRotationZs() const override {
        return {neutralJoints.data(), neutralJoints.size()};
    }

protected:
    std::array<float, 4u> positions{{0.0f, 0.0f, 0.0f, 0.0f}};
    std::array<std::uint32_t, 2u> blendShapeVertexIndices{{0u, 1u}};  // < getVertexPositionCount() (4)
    std::array<float, 2u> blendShapeDeltas{{0.0f, 0.0f}};             // one delta per vertex index
    std::array<std::uint16_t, 1u> skinWeightsJointIndices{{0u}};      // < getJointCount() (3)
    std::array<float, 1u> skinWeightsValues{{1.0f}};                  // one value per joint index
    std::array<float, 3u> neutralJoints{{0.0f, 0.0f, 0.0f}};          // == getJointCount() (3)
};

// Injects an out-of-range skin-weight joint index (getJointCount() is 3, so 3 is OOB).
class OutOfRangeSkinWeightReader : public SelfConsistentReader {
public:
    ArrayView<const std::uint16_t> getSkinWeightsJointIndices(std::uint16_t /*unused*/, std::uint32_t /*unused*/) const override {
        return {jointIndices.data(), jointIndices.size()};
    }

private:
    std::array<std::uint16_t, 1u> jointIndices{{3u}};  // >= getJointCount() (3) -> out of range
};

// Joint group output index exceeds the (max jointGroupJointIndex + 1) * 9 merge bound.
class OutOfRangeJointGroupReader : public SelfConsistentReader {
public:
    std::uint16_t getJointGroupCount() const override {
        return 1u;
    }

    ArrayView<const std::uint16_t> getJointGroupJointIndices(std::uint16_t /*unused*/) const override {
        return {jointGroupJointIndices.data(), jointGroupJointIndices.size()};
    }

    ArrayView<const std::uint16_t> getJointGroupOutputIndices(std::uint16_t /*unused*/) const override {
        return {outputIndices.data(), outputIndices.size()};
    }

private:
    std::array<std::uint16_t, 1u> jointGroupJointIndices{{0u}};  // bound becomes (0 + 1) * 9 = 9
    std::array<std::uint16_t, 1u> outputIndices{{100u}};         // >= 9 -> out of range
};

// Neutral-mesh position Y array is shorter than getVertexPositionCount(), so NeutralMeshPool reads past its end.
class ShortVertexPositionReader : public SelfConsistentReader {
public:
    ConstArrayView<float> getVertexPositionYs(std::uint16_t /*unused*/) const override {
        return {shortPositions.data(), shortPositions.size()};
    }

private:
    std::array<float, 3u> shortPositions{{0.0f, 0.0f, 0.0f}};  // < getVertexPositionCount() (4)
};

// Blend-shape delta Z array is shorter than the vertex-index array that drives the copy, so deltas are read OOB.
class ShortBlendShapeDeltaReader : public SelfConsistentReader {
public:
    ConstArrayView<float> getBlendShapeTargetDeltaZs(std::uint16_t /*unused*/, std::uint16_t /*unused*/) const override {
        return {shortDeltas.data(), shortDeltas.size()};
    }

private:
    std::array<float, 1u> shortDeltas{{0.0f}};  // < getBlendShapeTargetVertexIndices().size() (2)
};

// Neutral-joint rotation Z array is shorter than getJointCount(), so NeutralJointPool reads it out of bounds.
class ShortNeutralJointReader : public SelfConsistentReader {
public:
    ConstArrayView<float> getNeutralJointRotationZs() const override {
        return {shortJoints.data(), shortJoints.size()};
    }

private:
    std::array<float, 2u> shortJoints{{0.0f, 0.0f}};  // < getJointCount() (3)
};

}  // namespace

using TestGenePool = TestPool;

TEST_F(TestGenePool, Constructor) {
    GenePoolImpl genePool{arch.get(), {readers.data(), readers.size()}, gs4::GenePoolMask::All, &memRes};

    ASSERT_EQ(genePool.getDNACount(), readers.size());
    std::uint16_t meshCount = genePool.getMeshCount();
    ASSERT_EQ(meshCount, expectedReader->getMeshCount());
    for (std::uint16_t meshIndex = 0u; meshIndex < meshCount; meshIndex++) {
        ASSERT_EQ(genePool.getVertexCount(meshIndex), expectedReader->getVertexPositionCount(meshIndex));
        ASSERT_EQ(genePool.getBlendShapeTargetCount(meshIndex), expectedReader->getBlendShapeTargetCount(meshIndex));
        ASSERT_EQ(genePool.getSkinWeightsCount(meshIndex), expectedReader->getSkinWeightsCount(meshIndex));
        ASSERT_EQ(genePool.getMaximumInfluencesPerVertex(meshIndex), expectedReader->getMaximumInfluencePerVertex(meshIndex));
    }
    ASSERT_EQ(genePool.getJointCount(), expectedReader->getJointCount());
    ASSERT_EQ(genePool.getJointGroupCount(), expectedReader->getJointGroupCount());

    auto neutralMesh = genePool.getNeutralMeshes();
    const auto& expectedNeutralMesh = canonical::expectedNeutralMeshPoolValues;
    assertNeutralMeshPoolData(neutralMesh, expectedNeutralMesh);

    const auto& translations = genePool.getNeutralJoints(JointAttribute::Translation);
    const auto& expectedTranslations = canonical::expectedNeutralJointPoolTranslations;
    assertNeutralJointPool(translations, expectedTranslations);

    const auto& rotations = genePool.getNeutralJoints(JointAttribute::Rotation);
    const auto& expectedRotations = canonical::expectedNeutralJointPoolRotations;
    assertNeutralJointPool(rotations, expectedRotations);

    auto blendShapeIndices = genePool.getBlendShapeTargetVertexIndices();
    const auto& expectedBlendShapeIndices = canonical::expectedBlendShapePoolVertexIndices;
    assertBlendShapePoolVertexIndices(blendShapeIndices, expectedBlendShapeIndices);

    auto blendShapeDeltas = genePool.getBlendShapeTargetDeltas();
    ASSERT_EQ(canonical::expectedBlendShapePoolBucketOffsets.size(), blendShapeDeltas.bucketOffsets.rowCount());
    for (std::size_t mi = 0u; mi < blendShapeDeltas.bucketOffsets.rowCount(); mi++) {
        const auto& bucketOffset = blendShapeDeltas.bucketOffsets[mi];
        ASSERT_ELEMENTS_AND_SIZE_EQ(bucketOffset, canonical::expectedBlendShapePoolBucketOffsets[mi]);
    }
    ASSERT_ELEMENTS_AND_SIZE_EQ(blendShapeDeltas.bucketDNABlockOffsets, canonical::expectedBlendShapePoolBucketDNABlockOffsets);
    ASSERT_ELEMENTS_AND_SIZE_EQ(blendShapeDeltas.bucketVertexIndices, canonical::expectedBlendShapePoolBucketVertexIndices);
    ASSERT_ELEMENTS_AND_SIZE_EQ(blendShapeDeltas.dnaBlocks, canonical::expectedBlendShapePoolDNADeltas);
    ASSERT_ELEMENTS_AND_SIZE_EQ(blendShapeDeltas.archBlocks, canonical::expectedBlendShapePoolArchDeltas);
    ASSERT_ELEMENTS_AND_SIZE_EQ(blendShapeDeltas.dnaIndices, canonical::expectedBlendShapePoolDNAIndices);

    auto skinWeightIndices = genePool.getSkinWeightJointIndices();
    const auto& expectedSkinWeightIndices = canonical::expectedSWPoolJointIndices;
    assertSkinWeightPoolJointIndices(skinWeightIndices, expectedSkinWeightIndices);

    const auto skinWeightPoolWeights = genePool.getSkinWeightValues();
    const auto& expectedSkinWeightPoolWeights = canonical::expectedSWPoolWeights;
    assertSkinWeightPoolValues(skinWeightPoolWeights, expectedSkinWeightPoolWeights);

    const auto& jointBehaviorInputIndices = genePool.getJointBehaviorInputIndices();
    const auto& expectedJointBehaviorInputIndices = canonical::expectedJBPoolInputIndices;
    assertJointBehaviorPoolIndices(jointBehaviorInputIndices, expectedJointBehaviorInputIndices);

    const auto& jointBehaviorOutputIndices = genePool.getJointBehaviorOutputIndices();
    const auto& expectedJointBehaviorOutputIndices = canonical::expectedJBPoolOutputIndices;
    assertJointBehaviorPoolIndices(jointBehaviorOutputIndices, expectedJointBehaviorOutputIndices);

    const auto& jointBehaviorLODs = genePool.getJointBehaviorLODs();
    const auto& expectedJointBehaviorLODs = canonical::expectedJBPoolLODs;
    assertJointBehaviorPoolIndices(jointBehaviorLODs, expectedJointBehaviorLODs);

    const auto& expectedJointBehaviorValues = canonical::expectedJBPoolBlock;
    auto actualJointBehaviorValues = genePool.getJointBehaviorValues();
    assertJointBehaviorValues(actualJointBehaviorValues, expectedJointBehaviorValues);
}

TEST_F(TestGenePool, DNAMismatchError) {
    auto otherReader = MockedArchetypeReader{};
    readers.push_back(&otherReader);
    auto genePool =
        GenePool{arch.get(), readers.data(), static_cast<std::uint16_t>(readers.size()), gs4::GenePoolMask::All, &memRes};

    ASSERT_EQ(Status::get(), GenePool::DNAMismatch);
    auto genePoolImpl = PImplExtractor<GenePool>::get(genePool);
    ASSERT_TRUE(genePoolImpl->getIsNullGenePool());

    readers.pop_back();
    genePool = GenePool{arch.get(), readers.data(), static_cast<std::uint16_t>(readers.size()), gs4::GenePoolMask::All, &memRes};
    ASSERT_EQ(Status::isOk(), true);

    genePoolImpl = PImplExtractor<GenePool>::get(genePool);
    ASSERT_FALSE(genePoolImpl->getIsNullGenePool());
}

TEST_F(TestGenePool, DNAsEmpty) {
    auto otherReader = MockedArchetypeReader{};
    readers.push_back(&otherReader);
    auto genePool = GenePool{arch.get(), nullptr, 0u, gs4::GenePoolMask::All, &memRes};

    ASSERT_EQ(Status::get(), GenePool::DNAsEmpty);
    auto genePoolImpl = PImplExtractor<GenePool>::get(genePool);
    ASSERT_TRUE(genePoolImpl->getIsNullGenePool());

    readers.pop_back();
    genePool = GenePool{arch.get(), readers.data(), static_cast<std::uint16_t>(readers.size()), gs4::GenePoolMask::All, &memRes};
    ASSERT_EQ(Status::isOk(), true);
    genePoolImpl = PImplExtractor<GenePool>::get(genePool);
    ASSERT_FALSE(genePoolImpl->getIsNullGenePool());
}

TEST_F(TestGenePool, InvalidDNADataError) {
    OutOfRangeSkinWeightReader craftedReader;
    const dna::Reader* craftedReaders[] = {&craftedReader};
    auto genePool = GenePool{&craftedReader, craftedReaders, 1u, gs4::GenePoolMask::All, &memRes};

    ASSERT_EQ(Status::get(), GenePool::InvalidGenePool);
    auto genePoolImpl = PImplExtractor<GenePool>::get(genePool);
    ASSERT_TRUE(genePoolImpl->getIsNullGenePool());
}

TEST_F(TestGenePool, InvalidJointGroupOutputIndexError) {
    OutOfRangeJointGroupReader craftedReader;
    const dna::Reader* craftedReaders[] = {&craftedReader};
    auto genePool = GenePool{&craftedReader, craftedReaders, 1u, gs4::GenePoolMask::All, &memRes};

    ASSERT_EQ(Status::get(), GenePool::InvalidGenePool);
    auto genePoolImpl = PImplExtractor<GenePool>::get(genePool);
    ASSERT_TRUE(genePoolImpl->getIsNullGenePool());
}

TEST_F(TestGenePool, ShortVertexPositionError) {
    ShortVertexPositionReader craftedReader;
    const dna::Reader* craftedReaders[] = {&craftedReader};
    auto genePool = GenePool{&craftedReader, craftedReaders, 1u, gs4::GenePoolMask::All, &memRes};

    ASSERT_EQ(Status::get(), GenePool::InvalidGenePool);
    auto genePoolImpl = PImplExtractor<GenePool>::get(genePool);
    ASSERT_TRUE(genePoolImpl->getIsNullGenePool());
}

TEST_F(TestGenePool, ShortBlendShapeDeltaError) {
    ShortBlendShapeDeltaReader craftedReader;
    const dna::Reader* craftedReaders[] = {&craftedReader};
    auto genePool = GenePool{&craftedReader, craftedReaders, 1u, gs4::GenePoolMask::All, &memRes};

    ASSERT_EQ(Status::get(), GenePool::InvalidGenePool);
    auto genePoolImpl = PImplExtractor<GenePool>::get(genePool);
    ASSERT_TRUE(genePoolImpl->getIsNullGenePool());
}

TEST_F(TestGenePool, ShortNeutralJointError) {
    ShortNeutralJointReader craftedReader;
    const dna::Reader* craftedReaders[] = {&craftedReader};
    auto genePool = GenePool{&craftedReader, craftedReaders, 1u, gs4::GenePoolMask::All, &memRes};

    ASSERT_EQ(Status::get(), GenePool::InvalidGenePool);
    auto genePoolImpl = PImplExtractor<GenePool>::get(genePool);
    ASSERT_TRUE(genePoolImpl->getIsNullGenePool());
}

TEST_F(TestGenePool, GenePoolMaskNeutralMeshes) {
    auto mask = gs4::GenePoolMask::NeutralMeshes;
    auto genePool = GenePool{arch.get(), readers.data(), static_cast<std::uint16_t>(readers.size()), mask, &memRes};
    auto genePoolImpl = PImplExtractor<GenePool>::get(genePool);

    auto neutralMesh = genePoolImpl->getNeutralMeshes();
    const auto& expectedNeutralMesh = canonical::expectedNeutralMeshPoolValues;
    assertNeutralMeshPoolData(neutralMesh, expectedNeutralMesh);

    std::uint16_t meshCount = genePoolImpl->getMeshCount();
    ASSERT_EQ(meshCount, expectedReader->getMeshCount());
    for (std::uint16_t meshIndex = 0u; meshIndex < meshCount; meshIndex++) {
        ASSERT_EQ(genePoolImpl->getVertexCount(meshIndex), expectedReader->getVertexPositionCount(meshIndex));
        ASSERT_EQ(genePoolImpl->getBlendShapeTargetCount(meshIndex), 0u);
        ASSERT_EQ(genePoolImpl->getSkinWeightsCount(meshIndex), 0u);
        ASSERT_EQ(genePoolImpl->getMaximumInfluencesPerVertex(meshIndex), 0u);
    }
    ASSERT_EQ(genePoolImpl->getBlendShapeTargetVertexIndices().size(), 0u);
    auto blendShapeDeltas = genePoolImpl->getBlendShapeTargetDeltas();
    ASSERT_EQ(blendShapeDeltas.bucketOffsets.size(), 0u);
    ASSERT_EQ(blendShapeDeltas.bucketVertexIndices.size(), 0u);
    ASSERT_EQ(blendShapeDeltas.bucketDNABlockOffsets.size(), 0u);
    ASSERT_EQ(blendShapeDeltas.archBlocks.size(), 0u);
    ASSERT_EQ(blendShapeDeltas.dnaBlocks.size(), 0u);
    ASSERT_EQ(blendShapeDeltas.dnaIndices.size(), 0u);
    ASSERT_EQ(genePoolImpl->getSkinWeightJointIndices().size(), 0u);
    ASSERT_EQ(genePoolImpl->getSkinWeightValues().size(), 0u);
    ASSERT_EQ(genePoolImpl->getJointCount(), expectedReader->getJointCount());
    ASSERT_EQ(genePoolImpl->getNeutralJoints(JointAttribute::Translation).size(), 0u);
    ASSERT_EQ(genePoolImpl->getNeutralJoints(JointAttribute::Rotation).size(), 0u);
    ASSERT_EQ(genePoolImpl->getJointGroupCount(), 0u);
    ASSERT_EQ(genePoolImpl->getJointBehaviorLODs().size(), 0u);
    ASSERT_EQ(genePoolImpl->getJointBehaviorInputIndices().size(), 0u);
    ASSERT_EQ(genePoolImpl->getJointBehaviorOutputIndices().size(), 0u);
    ASSERT_EQ(genePoolImpl->getJointBehaviorValues().size(), 0u);
}

TEST_F(TestGenePool, GenePoolMaskBlendShapes) {
    auto mask = gs4::GenePoolMask::BlendShapes;
    auto genePool = GenePool{arch.get(), readers.data(), static_cast<std::uint16_t>(readers.size()), mask, &memRes};
    auto genePoolImpl = PImplExtractor<GenePool>::get(genePool);

    auto blendShapeIndices = genePoolImpl->getBlendShapeTargetVertexIndices();
    const auto& expectedBlendShapeIndices = canonical::expectedBlendShapePoolVertexIndices;
    assertBlendShapePoolVertexIndices(blendShapeIndices, expectedBlendShapeIndices);
    auto blendShapeDeltas = genePoolImpl->getBlendShapeTargetDeltas();
    ASSERT_EQ(canonical::expectedBlendShapePoolBucketOffsets.size(), blendShapeDeltas.bucketOffsets.rowCount());
    for (std::size_t mi = 0u; mi < blendShapeDeltas.bucketOffsets.rowCount(); mi++) {
        const auto& bucketOffset = blendShapeDeltas.bucketOffsets[mi];
        ASSERT_ELEMENTS_AND_SIZE_EQ(bucketOffset, canonical::expectedBlendShapePoolBucketOffsets[mi]);
    }
    ASSERT_ELEMENTS_AND_SIZE_EQ(blendShapeDeltas.bucketDNABlockOffsets, canonical::expectedBlendShapePoolBucketDNABlockOffsets);
    ASSERT_ELEMENTS_AND_SIZE_EQ(blendShapeDeltas.bucketVertexIndices, canonical::expectedBlendShapePoolBucketVertexIndices);
    ASSERT_ELEMENTS_AND_SIZE_EQ(blendShapeDeltas.dnaBlocks, canonical::expectedBlendShapePoolDNADeltas);
    ASSERT_ELEMENTS_AND_SIZE_EQ(blendShapeDeltas.archBlocks, canonical::expectedBlendShapePoolArchDeltas);
    ASSERT_ELEMENTS_AND_SIZE_EQ(blendShapeDeltas.dnaIndices, canonical::expectedBlendShapePoolDNAIndices);

    std::uint16_t meshCount = genePoolImpl->getMeshCount();
    ASSERT_EQ(meshCount, expectedReader->getMeshCount());
    for (std::uint16_t meshIndex = 0u; meshIndex < meshCount; meshIndex++) {
        ASSERT_EQ(genePoolImpl->getVertexCount(meshIndex), expectedReader->getVertexPositionCount(meshIndex));
        ASSERT_EQ(genePoolImpl->getSkinWeightsCount(meshIndex), 0u);
        ASSERT_EQ(genePoolImpl->getMaximumInfluencesPerVertex(meshIndex), 0u);
    }
    ASSERT_EQ(genePoolImpl->getNeutralMeshes().size(), 0u);
    ASSERT_EQ(genePoolImpl->getSkinWeightJointIndices().size(), 0u);
    ASSERT_EQ(genePoolImpl->getSkinWeightValues().size(), 0u);
    ASSERT_EQ(genePoolImpl->getJointCount(), expectedReader->getJointCount());
    ASSERT_EQ(genePoolImpl->getNeutralJoints(JointAttribute::Translation).size(), 0u);
    ASSERT_EQ(genePoolImpl->getNeutralJoints(JointAttribute::Rotation).size(), 0u);
    ASSERT_EQ(genePoolImpl->getJointGroupCount(), 0u);
    ASSERT_EQ(genePoolImpl->getJointBehaviorLODs().size(), 0u);
    ASSERT_EQ(genePoolImpl->getJointBehaviorInputIndices().size(), 0u);
    ASSERT_EQ(genePoolImpl->getJointBehaviorOutputIndices().size(), 0u);
    ASSERT_EQ(genePoolImpl->getJointBehaviorValues().size(), 0u);
}

TEST_F(TestGenePool, GenePoolMaskSkinWeights) {
    auto mask = gs4::GenePoolMask::SkinWeights;
    auto genePool = GenePool{arch.get(), readers.data(), static_cast<std::uint16_t>(readers.size()), mask, &memRes};
    auto genePoolImpl = PImplExtractor<GenePool>::get(genePool);

    auto skinWeightIndices = genePoolImpl->getSkinWeightJointIndices();
    const auto& expectedSkinWeightIndices = canonical::expectedSWPoolJointIndices;
    assertSkinWeightPoolJointIndices(skinWeightIndices, expectedSkinWeightIndices);

    const auto skinWeightPoolWeights = genePoolImpl->getSkinWeightValues();
    const auto& expectedSkinWeightPoolWeights = canonical::expectedSWPoolWeights;
    assertSkinWeightPoolValues(skinWeightPoolWeights, expectedSkinWeightPoolWeights);

    std::uint16_t meshCount = genePoolImpl->getMeshCount();
    ASSERT_EQ(meshCount, expectedReader->getMeshCount());
    for (std::uint16_t meshIndex = 0u; meshIndex < meshCount; meshIndex++) {
        ASSERT_EQ(genePoolImpl->getVertexCount(meshIndex), expectedReader->getVertexPositionCount(meshIndex));
        ASSERT_EQ(genePoolImpl->getBlendShapeTargetCount(meshIndex), 0u);
    }
    ASSERT_EQ(genePoolImpl->getNeutralMeshes().size(), 0u);
    ASSERT_EQ(genePoolImpl->getBlendShapeTargetVertexIndices().size(), 0u);
    auto blendShapeDeltas = genePoolImpl->getBlendShapeTargetDeltas();
    ASSERT_EQ(blendShapeDeltas.bucketOffsets.size(), 0u);
    ASSERT_EQ(blendShapeDeltas.bucketVertexIndices.size(), 0u);
    ASSERT_EQ(blendShapeDeltas.bucketDNABlockOffsets.size(), 0u);
    ASSERT_EQ(blendShapeDeltas.archBlocks.size(), 0u);
    ASSERT_EQ(blendShapeDeltas.dnaBlocks.size(), 0u);
    ASSERT_EQ(blendShapeDeltas.dnaIndices.size(), 0u);
    ASSERT_EQ(genePoolImpl->getJointCount(), expectedReader->getJointCount());
    ASSERT_EQ(genePoolImpl->getNeutralJoints(JointAttribute::Translation).size(), 0u);
    ASSERT_EQ(genePoolImpl->getNeutralJoints(JointAttribute::Rotation).size(), 0u);
    ASSERT_EQ(genePoolImpl->getJointGroupCount(), 0u);
    ASSERT_EQ(genePoolImpl->getJointBehaviorLODs().size(), 0u);
    ASSERT_EQ(genePoolImpl->getJointBehaviorInputIndices().size(), 0u);
    ASSERT_EQ(genePoolImpl->getJointBehaviorOutputIndices().size(), 0u);
    ASSERT_EQ(genePoolImpl->getJointBehaviorValues().size(), 0u);
}

TEST_F(TestGenePool, GenePoolMaskNeutralJoint) {
    auto mask = gs4::GenePoolMask::NeutralJoints;
    auto genePool = GenePool{arch.get(), readers.data(), static_cast<std::uint16_t>(readers.size()), mask, &memRes};
    auto genePoolImpl = PImplExtractor<GenePool>::get(genePool);

    const auto& translations = genePoolImpl->getNeutralJoints(JointAttribute::Translation);
    const auto& expectedTranslations = canonical::expectedNeutralJointPoolTranslations;
    assertNeutralJointPool(translations, expectedTranslations);

    const auto& rotations = genePoolImpl->getNeutralJoints(JointAttribute::Rotation);
    const auto& expectedRotations = canonical::expectedNeutralJointPoolRotations;
    assertNeutralJointPool(rotations, expectedRotations);

    std::uint16_t meshCount = genePoolImpl->getMeshCount();
    ASSERT_EQ(meshCount, expectedReader->getMeshCount());
    for (std::uint16_t meshIndex = 0u; meshIndex < meshCount; meshIndex++) {
        ASSERT_EQ(genePoolImpl->getVertexCount(meshIndex), expectedReader->getVertexPositionCount(meshIndex));
        ASSERT_EQ(genePoolImpl->getBlendShapeTargetCount(meshIndex), 0u);
        ASSERT_EQ(genePoolImpl->getSkinWeightsCount(meshIndex), 0u);
        ASSERT_EQ(genePoolImpl->getMaximumInfluencesPerVertex(meshIndex), 0u);
    }
    ASSERT_EQ(genePoolImpl->getNeutralMeshes().size(), 0u);
    ASSERT_EQ(genePoolImpl->getBlendShapeTargetVertexIndices().size(), 0u);
    auto blendShapeDeltas = genePoolImpl->getBlendShapeTargetDeltas();
    ASSERT_EQ(blendShapeDeltas.bucketOffsets.size(), 0u);
    ASSERT_EQ(blendShapeDeltas.bucketVertexIndices.size(), 0u);
    ASSERT_EQ(blendShapeDeltas.bucketDNABlockOffsets.size(), 0u);
    ASSERT_EQ(blendShapeDeltas.archBlocks.size(), 0u);
    ASSERT_EQ(blendShapeDeltas.dnaBlocks.size(), 0u);
    ASSERT_EQ(blendShapeDeltas.dnaIndices.size(), 0u);
    ASSERT_EQ(genePoolImpl->getSkinWeightJointIndices().size(), 0u);
    ASSERT_EQ(genePoolImpl->getSkinWeightValues().size(), 0u);
    ASSERT_EQ(genePoolImpl->getJointCount(), expectedReader->getJointCount());
    ASSERT_EQ(genePoolImpl->getJointGroupCount(), 0u);
    ASSERT_EQ(genePoolImpl->getJointBehaviorLODs().size(), 0u);
    ASSERT_EQ(genePoolImpl->getJointBehaviorInputIndices().size(), 0u);
    ASSERT_EQ(genePoolImpl->getJointBehaviorOutputIndices().size(), 0u);
    ASSERT_EQ(genePoolImpl->getJointBehaviorValues().size(), 0u);
}

TEST_F(TestGenePool, GenePoolMaskJointBehavior) {
    auto mask = gs4::GenePoolMask::JointBehavior;
    auto genePool = GenePool{arch.get(), readers.data(), static_cast<std::uint16_t>(readers.size()), mask, &memRes};
    auto genePoolImpl = PImplExtractor<GenePool>::get(genePool);

    const auto& jointBehaviorInputIndices = genePoolImpl->getJointBehaviorInputIndices();
    const auto& expectedJointBehaviorInputIndices = canonical::expectedJBPoolInputIndices;
    assertJointBehaviorPoolIndices(jointBehaviorInputIndices, expectedJointBehaviorInputIndices);

    const auto& jointBehaviorOutputIndices = genePoolImpl->getJointBehaviorOutputIndices();
    const auto& expectedJointBehaviorOutputIndices = canonical::expectedJBPoolOutputIndices;
    assertJointBehaviorPoolIndices(jointBehaviorOutputIndices, expectedJointBehaviorOutputIndices);

    const auto& jointBehaviorLODs = genePoolImpl->getJointBehaviorLODs();
    const auto& expectedJointBehaviorLODs = canonical::expectedJBPoolLODs;
    assertJointBehaviorPoolIndices(jointBehaviorLODs, expectedJointBehaviorLODs);

    const auto& expectedJointBehaviorValues = canonical::expectedJBPoolBlock;
    auto actualJointBehaviorValues = genePoolImpl->getJointBehaviorValues();
    assertJointBehaviorValues(actualJointBehaviorValues, expectedJointBehaviorValues);

    std::uint16_t meshCount = genePoolImpl->getMeshCount();
    ASSERT_EQ(meshCount, expectedReader->getMeshCount());
    for (std::uint16_t meshIndex = 0u; meshIndex < meshCount; meshIndex++) {
        ASSERT_EQ(genePoolImpl->getVertexCount(meshIndex), expectedReader->getVertexPositionCount(meshIndex));
        ASSERT_EQ(genePoolImpl->getBlendShapeTargetCount(meshIndex), 0u);
        ASSERT_EQ(genePoolImpl->getSkinWeightsCount(meshIndex), 0u);
        ASSERT_EQ(genePoolImpl->getMaximumInfluencesPerVertex(meshIndex), 0u);
    }
    ASSERT_EQ(genePoolImpl->getNeutralMeshes().size(), 0u);
    ASSERT_EQ(genePoolImpl->getBlendShapeTargetVertexIndices().size(), 0u);
    auto blendShapeDeltas = genePoolImpl->getBlendShapeTargetDeltas();
    ASSERT_EQ(blendShapeDeltas.bucketOffsets.size(), 0u);
    ASSERT_EQ(blendShapeDeltas.bucketVertexIndices.size(), 0u);
    ASSERT_EQ(blendShapeDeltas.bucketDNABlockOffsets.size(), 0u);
    ASSERT_EQ(blendShapeDeltas.archBlocks.size(), 0u);
    ASSERT_EQ(blendShapeDeltas.dnaBlocks.size(), 0u);
    ASSERT_EQ(blendShapeDeltas.dnaIndices.size(), 0u);
    ASSERT_EQ(genePoolImpl->getSkinWeightJointIndices().size(), 0u);
    ASSERT_EQ(genePoolImpl->getSkinWeightValues().size(), 0u);
    ASSERT_EQ(genePoolImpl->getJointCount(), expectedReader->getJointCount());
    ASSERT_EQ(genePoolImpl->getNeutralJoints(JointAttribute::Translation).size(), 0u);
    ASSERT_EQ(genePoolImpl->getNeutralJoints(JointAttribute::Rotation).size(), 0u);
}

TEST_F(TestGenePool, GenePoolFromToStream) {
    auto stream = pma::makeScoped<trio::MemoryStream>();
    GenePool{arch.get(), readers.data(), static_cast<std::uint16_t>(readers.size())}.dump(stream.get());
    stream->seek(0u);
    auto genePool = GenePool{stream.get()};
    auto genePoolImpl = PImplExtractor<GenePool>::get(genePool);

    std::uint16_t meshCount = genePoolImpl->getMeshCount();
    ASSERT_EQ(meshCount, expectedReader->getMeshCount());
    auto neutralMesh = genePoolImpl->getNeutralMeshes();
    const auto& expectedNeutralMesh = canonical::expectedNeutralMeshPoolValues;
    assertNeutralMeshPoolData(neutralMesh, expectedNeutralMesh);

    auto blendShapeIndices = genePoolImpl->getBlendShapeTargetVertexIndices();
    const auto& expectedBlendShapeIndices = canonical::expectedBlendShapePoolVertexIndices;
    assertBlendShapePoolVertexIndices(blendShapeIndices, expectedBlendShapeIndices);
    auto blendShapeDeltas = genePoolImpl->getBlendShapeTargetDeltas();
    ASSERT_EQ(canonical::expectedBlendShapePoolBucketOffsets.size(), blendShapeDeltas.bucketOffsets.rowCount());
    for (std::size_t mi = 0u; mi < blendShapeDeltas.bucketOffsets.rowCount(); mi++) {
        const auto& bucketOffset = blendShapeDeltas.bucketOffsets[mi];
        ASSERT_ELEMENTS_AND_SIZE_EQ(bucketOffset, canonical::expectedBlendShapePoolBucketOffsets[mi]);
    }
    ASSERT_ELEMENTS_AND_SIZE_EQ(blendShapeDeltas.bucketDNABlockOffsets, canonical::expectedBlendShapePoolBucketDNABlockOffsets);
    ASSERT_ELEMENTS_AND_SIZE_EQ(blendShapeDeltas.bucketVertexIndices, canonical::expectedBlendShapePoolBucketVertexIndices);
    ASSERT_ELEMENTS_AND_SIZE_EQ(blendShapeDeltas.dnaBlocks, canonical::expectedBlendShapePoolDNADeltas);
    ASSERT_ELEMENTS_AND_SIZE_EQ(blendShapeDeltas.archBlocks, canonical::expectedBlendShapePoolArchDeltas);
    ASSERT_ELEMENTS_AND_SIZE_EQ(blendShapeDeltas.dnaIndices, canonical::expectedBlendShapePoolDNAIndices);

    auto skinWeightIndices = genePoolImpl->getSkinWeightJointIndices();
    const auto& expectedSkinWeightIndices = canonical::expectedSWPoolJointIndices;
    assertSkinWeightPoolJointIndices(skinWeightIndices, expectedSkinWeightIndices);

    const auto skinWeightPoolWeights = genePoolImpl->getSkinWeightValues();
    const auto& expectedSkinWeightPoolWeights = canonical::expectedSWPoolWeights;
    assertSkinWeightPoolValues(skinWeightPoolWeights, expectedSkinWeightPoolWeights);

    const auto& translations = genePoolImpl->getNeutralJoints(JointAttribute::Translation);
    const auto& expectedTranslations = canonical::expectedNeutralJointPoolTranslations;
    assertNeutralJointPool(translations, expectedTranslations);

    const auto& rotations = genePoolImpl->getNeutralJoints(JointAttribute::Rotation);
    const auto& expectedRotations = canonical::expectedNeutralJointPoolRotations;
    assertNeutralJointPool(rotations, expectedRotations);

    const auto& jointBehaviorInputIndices = genePoolImpl->getJointBehaviorInputIndices();
    const auto& expectedJointBehaviorInputIndices = canonical::expectedJBPoolInputIndices;
    assertJointBehaviorPoolIndices(jointBehaviorInputIndices, expectedJointBehaviorInputIndices);

    const auto& jointBehaviorOutputIndices = genePoolImpl->getJointBehaviorOutputIndices();
    const auto& expectedJointBehaviorOutputIndices = canonical::expectedJBPoolOutputIndices;
    assertJointBehaviorPoolIndices(jointBehaviorOutputIndices, expectedJointBehaviorOutputIndices);

    const auto& jointBehaviorLODs = genePoolImpl->getJointBehaviorLODs();
    const auto& expectedJointBehaviorLODs = canonical::expectedJBPoolLODs;
    assertJointBehaviorPoolIndices(jointBehaviorLODs, expectedJointBehaviorLODs);

    const auto& expectedJointBehaviorValues = canonical::expectedJBPoolBlock;
    auto actualJointBehaviorValues = genePoolImpl->getJointBehaviorValues();
    assertJointBehaviorValues(actualJointBehaviorValues, expectedJointBehaviorValues);
}

TEST_F(TestGenePool, InvalidStreamRejected) {
    // Serialize a valid pool, then tamper a single stored joint-behavior output index so it exceeds the jointCount x 9
    // structure that splicing writes through. The stream path carries no source DNA to validate against, so this
    // exercises GenePoolImpl::isValid() rejecting a blob that deserializes cleanly but holds out-of-range indices.
    auto stream = pma::makeScoped<trio::MemoryStream>();
    GenePool{arch.get(), readers.data(), static_cast<std::uint16_t>(readers.size())}.dump(stream.get());

#if defined(__GNUC__) && !defined(__clang__)
    #pragma GCC diagnostic push
    #pragma GCC diagnostic ignored "-Wuseless-cast"
#endif
    const auto streamSize = static_cast<std::size_t>(stream->size());
#if defined(__GNUC__) && !defined(__clang__)
    #pragma GCC diagnostic pop
#endif
    std::vector<char> buffer(streamSize);
    stream->seek(0u);
    stream->read(buffer.data(), buffer.size());

    // The merged JointGroup-1 output indices {19, 20, 21, 22, 23} are stored as consecutive big-endian uint16_t (the
    // archive uses terse::Endianness::Network). That run is unique in the blob, so locating it pins the tamper to the
    // joint-behavior output indices without hard-coding an absolute offset; if the layout ever drifts the search below
    // fails loudly rather than the test silently passing.
    const std::array<char, 10> needle{{0, 19, 0, 20, 0, 21, 0, 22, 0, 23}};
    auto found = std::search(buffer.begin(), buffer.end(), needle.begin(), needle.end());
    ASSERT_NE(found, buffer.end());
    ASSERT_EQ(std::search(std::next(found), buffer.end(), needle.begin(), needle.end()), buffer.end());

    // Rewrite the last element (23) to 100, which is >= jointCount * 9 (== 27) and therefore out of range.
    const auto lastElementOffset = static_cast<std::uint64_t>(std::distance(buffer.begin(), found) + 8);
    const std::array<char, 2> tampered{{0, 100}};
    stream->seek(lastElementOffset);
    stream->write(tampered.data(), tampered.size());

    stream->seek(0u);
    auto genePool = GenePool{stream.get()};
    auto genePoolImpl = PImplExtractor<GenePool>::get(genePool);

    ASSERT_EQ(Status::get(), GenePool::InvalidGenePool);
    ASSERT_TRUE(genePoolImpl->getIsNullGenePool());
}

}  // namespace gs4

#ifdef _MSC_VER
    #pragma warning(pop)
#endif
