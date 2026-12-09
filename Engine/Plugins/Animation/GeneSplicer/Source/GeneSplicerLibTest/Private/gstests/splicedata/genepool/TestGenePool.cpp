// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "gstests/Assertions.h"
#include "gstests/splicedata/genepool/TestPool.h"

#include "genesplicer/CalculationType.h"
#include "genesplicer/splicedata/DNADataValidation.h"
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
#include <numeric>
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

// Well-formed single joint group, used as the base for the two LOD-specific crafted readers below.
class JointGroupReader : public SelfConsistentReader {
public:
    std::uint16_t getLODCount() const override {
        return 2u;
    }

    std::uint16_t getJointGroupCount() const override {
        return 1u;
    }

    ArrayView<const std::uint16_t> getJointGroupJointIndices(std::uint16_t /*unused*/) const override {
        return {jointGroupJointIndices.data(), jointGroupJointIndices.size()};
    }

    ArrayView<const std::uint16_t> getJointGroupOutputIndices(std::uint16_t /*unused*/) const override {
        return {outputIndices.data(), outputIndices.size()};
    }

    ArrayView<const std::uint16_t> getJointGroupLODs(std::uint16_t /*unused*/) const override {
        return {lods.data(), lods.size()};
    }

    ArrayView<const std::uint16_t> getJointGroupInputIndices(std::uint16_t /*unused*/) const override {
        return {inputIndices.data(), inputIndices.size()};
    }

    ArrayView<const float> getJointGroupValues(std::uint16_t /*unused*/) const override {
        return {values.data(), values.size()};
    }

protected:
    std::array<std::uint16_t, 1u> jointGroupJointIndices{{0u}};  // output-index bound becomes (0 + 1) * 9 = 9
    std::array<std::uint16_t, 2u> outputIndices{{0u, 1u}};
    std::array<std::uint16_t, 2u> lods{{2u, 1u}};  // both <= outputIndices.size() (2), one entry per LOD
    // The group's value matrix is outputIndices x inputIndices, so naming outputs requires declaring inputs and one
    // value row per output index.
    std::array<std::uint16_t, 1u> inputIndices{{0u}};
    std::array<float, 2u> values{{0.0f, 0.0f}};
};

// Declares two LODs but supplies a single LOD bound. populateJointVariableAttributeIndices asserts
// lodSizes.size() == lodCount and then uses lodSizes[lod] as a loop bound, so under NDEBUG the short array is read
// out of bounds and the resulting value indexes outputIndices.
class ShortJointGroupLODsReader : public JointGroupReader {
public:
    ArrayView<const std::uint16_t> getJointGroupLODs(std::uint16_t /*unused*/) const override {
        return {shortLODs.data(), shortLODs.size()};
    }

private:
    std::array<std::uint16_t, 1u> shortLODs{{2u}};  // < getLODCount() (2)
};

// LOD bound exceeds the group's output-index count, so it overruns outputIndices when used as a row count.
class OutOfRangeJointGroupLODReader : public JointGroupReader {
public:
    ArrayView<const std::uint16_t> getJointGroupLODs(std::uint16_t /*unused*/) const override {
        return {badLODs.data(), badLODs.size()};
    }

private:
    std::array<std::uint16_t, 2u> badLODs{{5u, 1u}};  // 5 > outputIndices.size() (2)
};

class IncreasingJointGroupLODReader : public JointGroupReader {
public:
    IncreasingJointGroupLODReader() {
        lods = {{1u, 2u}};
    }
};

// Two declared joints with `count_` neutral joint entries. The extra entries have valid parents only when asked to.
class ExtraNeutralJointReader : public SelfConsistentReader {
public:
    explicit ExtraNeutralJointReader(std::size_t count_ = 3u, bool validParents_ = false) :
        count{count_},
        validParents{validParents_} {
    }

    std::uint16_t getJointCount() const override {
        return 2u;
    }

    std::uint16_t getJointParentIndex(std::uint16_t index) const override {
        return ((validParents && (index < count)) || (index < getJointCount())) ? index : static_cast<std::uint16_t>(65535u);
    }

    ConstArrayView<float> getNeutralJointTranslationXs() const override {
        return {neutralJoints.data(), count};
    }

    ConstArrayView<float> getNeutralJointTranslationYs() const override {
        return {neutralJoints.data(), count};
    }

    ConstArrayView<float> getNeutralJointTranslationZs() const override {
        return {neutralJoints.data(), count};
    }

    ConstArrayView<float> getNeutralJointRotationXs() const override {
        return {neutralJoints.data(), count};
    }

    ConstArrayView<float> getNeutralJointRotationYs() const override {
        return {neutralJoints.data(), count};
    }

    ConstArrayView<float> getNeutralJointRotationZs() const override {
        return {neutralJoints.data(), count};
    }

private:
    std::size_t count;
    bool validParents;
};

// One joint group over all three joints with every attribute position named (27 outputs, one input) and two LODs.
// The two variants agree on everything except which LOD the outputs belong to: all at LOD 0 or all at LOD 1.
class SplitLODReader : public SelfConsistentReader {
public:
    explicit SplitLODReader(bool allAtLowestDetail) :
        lods{{27u, allAtLowestDetail ? static_cast<std::uint16_t>(27u) : static_cast<std::uint16_t>(0u)}} {
        std::iota(outputs.begin(), outputs.end(), static_cast<std::uint16_t>(0u));
    }

    std::uint16_t getLODCount() const override {
        return 2u;
    }

    std::uint16_t getJointGroupCount() const override {
        return 1u;
    }

    ArrayView<const std::uint16_t> getJointGroupJointIndices(std::uint16_t /*unused*/) const override {
        return {joints.data(), joints.size()};
    }

    ArrayView<const std::uint16_t> getJointGroupOutputIndices(std::uint16_t /*unused*/) const override {
        return {outputs.data(), outputs.size()};
    }

    ArrayView<const std::uint16_t> getJointGroupLODs(std::uint16_t /*unused*/) const override {
        return {lods.data(), lods.size()};
    }

    ArrayView<const std::uint16_t> getJointGroupInputIndices(std::uint16_t /*unused*/) const override {
        return {inputs.data(), inputs.size()};
    }

    ArrayView<const float> getJointGroupValues(std::uint16_t /*unused*/) const override {
        return {values.data(), values.size()};
    }

private:
    std::array<std::uint16_t, 3u> joints{{0u, 1u, 2u}};
    std::array<std::uint16_t, 27u> outputs{};
    std::array<std::uint16_t, 1u> inputs{{0u}};
    std::array<float, 27u> values{};
    std::array<std::uint16_t, 2u> lods;
};

// One joint group whose input span does not fit the uint16 width the pool sizes its accumulators with. The values
// cover the matrix, so the reader is self-consistent; only the width is unrepresentable.
class WideInputSpanReader : public SelfConsistentReader {
public:
    WideInputSpanReader() :
        inputs(65537u),
        values(65537u, 0.0f) {
        for (std::size_t i = 0u; i < inputs.size(); ++i) {
            inputs[i] = static_cast<std::uint16_t>(i);
        }
    }

    std::uint16_t getLODCount() const override {
        return 1u;
    }

    std::uint16_t getJointGroupCount() const override {
        return 1u;
    }

    ArrayView<const std::uint16_t> getJointGroupJointIndices(std::uint16_t /*unused*/) const override {
        return {joints.data(), joints.size()};
    }

    ArrayView<const std::uint16_t> getJointGroupOutputIndices(std::uint16_t /*unused*/) const override {
        return {outputs.data(), outputs.size()};
    }

    ArrayView<const std::uint16_t> getJointGroupLODs(std::uint16_t /*unused*/) const override {
        return {lods.data(), lods.size()};
    }

    ArrayView<const std::uint16_t> getJointGroupInputIndices(std::uint16_t /*unused*/) const override {
        return {inputs.data(), inputs.size()};
    }

    ArrayView<const float> getJointGroupValues(std::uint16_t /*unused*/) const override {
        return {values.data(), values.size()};
    }

private:
    std::array<std::uint16_t, 1u> joints{{0u}};
    std::array<std::uint16_t, 1u> outputs{{0u}};
    std::array<std::uint16_t, 1u> lods{{1u}};
    Vector<std::uint16_t> inputs;
    Vector<float> values;
};

// A rig with 7282 joints: the last joint's attribute block starts at output index 65529, so its group's output-index
// bound (7282 * 9 = 65538) no longer fits a uint16. The group names that joint's last two attributes.
class LargeRigReader : public SelfConsistentReader {
public:
    static constexpr std::uint16_t jointCount = 7282u;

    LargeRigReader() :
        neutralJoints(jointCount, 0.0f) {
    }

    std::uint16_t getJointCount() const override {
        return jointCount;
    }

    std::uint16_t getJointParentIndex(std::uint16_t /*unused*/) const override {
        return 0u;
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

    std::uint16_t getLODCount() const override {
        return 1u;
    }

    std::uint16_t getJointGroupCount() const override {
        return 1u;
    }

    ArrayView<const std::uint16_t> getJointGroupJointIndices(std::uint16_t /*unused*/) const override {
        return {joints.data(), joints.size()};
    }

    ArrayView<const std::uint16_t> getJointGroupOutputIndices(std::uint16_t /*unused*/) const override {
        return {outputs.data(), outputs.size()};
    }

    ArrayView<const std::uint16_t> getJointGroupLODs(std::uint16_t /*unused*/) const override {
        return {lods.data(), lods.size()};
    }

    ArrayView<const std::uint16_t> getJointGroupInputIndices(std::uint16_t /*unused*/) const override {
        return {inputs.data(), inputs.size()};
    }

    ArrayView<const float> getJointGroupValues(std::uint16_t /*unused*/) const override {
        return {values.data(), values.size()};
    }

private:
    Vector<float> neutralJoints;
    std::array<std::uint16_t, 1u> joints{{7281u}};
    std::array<std::uint16_t, 2u> outputs{{65534u, 65535u}};
    std::array<std::uint16_t, 1u> lods{{2u}};
    std::array<std::uint16_t, 1u> inputs{{0u}};
    std::array<float, 2u> values{{0.0f, 0.0f}};
};

constexpr std::uint16_t LargeRigReader::jointCount;

// More skin weight rows than the mesh has vertices (4).
class MoreSkinRowsThanVerticesReader : public SelfConsistentReader {
public:
    std::uint32_t getSkinWeightsCount(std::uint16_t /*unused*/) const override {
        return 5u;
    }
};

struct RepeatedJointOutputOffsets {
    void operator()(Vector<TiledMatrix2D<16>>& /*unused*/, Vector<std::uint8_t>& offsets, std::uint8_t& translationCount) {
        const std::uint8_t offset = offsets[0u];
        offsets.assign(256u, offset);
        translationCount = 0u;
    }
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

TEST_F(TestGenePool, ShortJointGroupLODsError) {
    ShortJointGroupLODsReader craftedReader;
    const dna::Reader* craftedReaders[] = {&craftedReader};
    auto genePool = GenePool{&craftedReader, craftedReaders, 1u, gs4::GenePoolMask::All, &memRes};

    ASSERT_EQ(Status::get(), GenePool::InvalidGenePool);
    auto genePoolImpl = PImplExtractor<GenePool>::get(genePool);
    ASSERT_TRUE(genePoolImpl->getIsNullGenePool());
}

TEST_F(TestGenePool, OutOfRangeJointGroupLODError) {
    OutOfRangeJointGroupLODReader craftedReader;
    const dna::Reader* craftedReaders[] = {&craftedReader};
    auto genePool = GenePool{&craftedReader, craftedReaders, 1u, gs4::GenePoolMask::All, &memRes};

    ASSERT_EQ(Status::get(), GenePool::InvalidGenePool);
    auto genePoolImpl = PImplExtractor<GenePool>::get(genePool);
    ASSERT_TRUE(genePoolImpl->getIsNullGenePool());
}

TEST_F(TestGenePool, IncreasingJointGroupLODsRejected) {
    IncreasingJointGroupLODReader craftedReader;
    const Reader* dnas[] = {&craftedReader};
    GenePool genePool{&craftedReader, dnas, 1u, GenePoolMask::JointBehavior};
    ASSERT_EQ(Status::get(), GenePool::InvalidGenePool);
    ASSERT_TRUE(PImplExtractor<GenePool>::get(genePool)->getIsNullGenePool());
}

TEST_F(TestGenePool, ExtraNeutralJointWithoutParentRejected) {
    ExtraNeutralJointReader craftedReader;
    const Reader* dnas[] = {&craftedReader};
    GenePool genePool{&craftedReader, dnas, 1u, GenePoolMask::NeutralJoints};
    ASSERT_EQ(Status::get(), GenePool::InvalidGenePool);
    ASSERT_TRUE(PImplExtractor<GenePool>::get(genePool)->getIsNullGenePool());
}

TEST_F(TestGenePool, ExtraNeutralJointsWithParentsAccepted) {
    ExtraNeutralJointReader craftedReader{3u, true};
    const Reader* dnas[] = {&craftedReader};
    GenePool genePool{&craftedReader, dnas, 1u, GenePoolMask::NeutralJoints};
    ASSERT_TRUE(Status::isOk());
    ASSERT_FALSE(PImplExtractor<GenePool>::get(genePool)->getIsNullGenePool());
}

TEST_F(TestGenePool, ExtraNeutralRotationBlocksAccepted) {
    class ExtraRotationReader : public ExtraNeutralJointReader {
    public:
        ExtraRotationReader() :
            ExtraNeutralJointReader{2u, true},
            rotations(32u, 0.0f) {
        }

        ConstArrayView<float> getNeutralJointRotationXs() const override {
            return {rotations};
        }

        ConstArrayView<float> getNeutralJointRotationYs() const override {
            return {rotations};
        }

        ConstArrayView<float> getNeutralJointRotationZs() const override {
            return {rotations};
        }

    private:
        Vector<float> rotations;
    } reader;

    const Reader* dnas[] = {&reader};
    GenePool genePool{&reader, dnas, 1u, GenePoolMask::NeutralJoints};
    ASSERT_TRUE(Status::isOk());
    auto stream = makeScoped<MemoryStream>();
    genePool.dump(stream.get());
    stream->seek(0u);
    GenePool reloaded{stream.get()};
    EXPECT_TRUE(Status::isOk());
    EXPECT_EQ(reloaded.getJointCount(), genePool.getJointCount());
}

TEST_F(TestGenePool, ShorterNeutralJointDNARejected) {
    ExtraNeutralJointReader archetype{3u, true};
    ExtraNeutralJointReader shorterDNA{2u, true};
    const Reader* dnas[] = {&shorterDNA};
    GenePool genePool{&archetype, dnas, 1u, GenePoolMask::NeutralJoints};
    ASSERT_EQ(Status::get(), GenePool::DNAMismatch);
    ASSERT_TRUE(PImplExtractor<GenePool>::get(genePool)->getIsNullGenePool());
}

TEST_F(TestGenePool, ExtraNeutralJointDNAWithoutArchetypeParentRejected) {
    ExtraNeutralJointReader archetype{2u, true};
    ExtraNeutralJointReader longerDNA{3u, true};
    const Reader* dnas[] = {&longerDNA};
    GenePool genePool{&archetype, dnas, 1u, GenePoolMask::NeutralJoints};
    ASSERT_EQ(Status::get(), GenePool::DNAMismatch);
    ASSERT_TRUE(PImplExtractor<GenePool>::get(genePool)->getIsNullGenePool());
}

TEST_F(TestGenePool, IncreasingJointBehaviorLODsRejected) {
    GenePool genePool{arch.get(), readers.data(), static_cast<std::uint16_t>(readers.size())};
    auto impl = static_cast<GenePoolImpl*>(PImplExtractor<GenePool>::get(genePool));
    auto& lods = const_cast<VariableWidthMatrix<std::uint16_t>&>(impl->getJointBehaviorLODs());
    ASSERT_GT(lods[0u][0u], lods[0u][1u]);
    std::swap(lods[0u][0u], lods[0u][1u]);
    auto stream = pma::makeScoped<trio::MemoryStream>();
    genePool.dump(stream.get());
    stream->seek(0u);
    GenePool reloaded{stream.get()};
    ASSERT_EQ(Status::get(), GenePool::InvalidGenePool);
    ASSERT_TRUE(PImplExtractor<GenePool>::get(reloaded)->getIsNullGenePool());
}

TEST_F(TestGenePool, RepeatedJointBehaviorOutputOffsetsRejected) {
    GenePool genePool{arch.get(), readers.data(), static_cast<std::uint16_t>(readers.size())};
    auto impl = static_cast<GenePoolImpl*>(PImplExtractor<GenePool>::get(genePool));
    auto& joint = const_cast<SingleJointBehavior&>(impl->getJointBehaviorValues()[0u]);
    ASSERT_NE(joint.getOutputOffsets().size(), 0u);
    RepeatedJointOutputOffsets tamper;
    joint.serialize(tamper);
    auto stream = pma::makeScoped<trio::MemoryStream>();
    genePool.dump(stream.get());
    stream->seek(0u);
    GenePool reloaded{stream.get()};
    ASSERT_EQ(Status::get(), GenePool::InvalidGenePool);
    ASSERT_TRUE(PImplExtractor<GenePool>::get(reloaded)->getIsNullGenePool());
}

// Counterpart to the two rejections above: a LOD array that is exactly as long as the declared LOD count, with a bound
// equal to the full output-index count, is well-formed and must still be accepted. Guards against the validator
// tightening into a false reject.
TEST_F(TestGenePool, WellFormedJointGroupLODsAccepted) {
    JointGroupReader craftedReader;
    const dna::Reader* craftedReaders[] = {&craftedReader};
    auto genePool = GenePool{&craftedReader, craftedReaders, 1u, gs4::GenePoolMask::All, &memRes};

    ASSERT_EQ(Status::isOk(), true);
    auto genePoolImpl = PImplExtractor<GenePool>::get(genePool);
    ASSERT_FALSE(genePoolImpl->getIsNullGenePool());
}

TEST_F(TestGenePool, OutputsAtDifferentLODsAcrossReadersMergeOnce) {
    // The pool merges each group's output indices LOD by LOD into a holder sized for the union (jointCount * 9). Two
    // readers placing the same outputs at different LODs used to emit them once per LOD, writing twice the union into
    // that holder. Both readers pass every per-reader and pairwise check, so only the merge can get this right.
    SplitLODReader archetypeReader{false};
    SplitLODReader dnaReader{true};
    const Reader* dnas[] = {&dnaReader};
    GenePool genePool{&archetypeReader, dnas, 1u, GenePoolMask::JointBehavior, &memRes};
    ASSERT_TRUE(Status::isOk());
    auto impl = static_cast<GenePoolImpl*>(PImplExtractor<GenePool>::get(genePool));
    ASSERT_FALSE(impl->getIsNullGenePool());

    EXPECT_EQ(impl->getJointBehaviorOutputIndices()[0u].size(), 27u);
    const auto lods = impl->getJointBehaviorLODs()[0u];
    ASSERT_EQ(lods.size(), 2u);
    // Every output keeps its lowest-detail membership, so all 27 are already present at LOD 1.
    EXPECT_EQ(lods[0u], 27u);
    EXPECT_EQ(lods[1u], 27u);
}

TEST_F(TestGenePool, InputSpanBeyondUint16Rejected) {
    // JointBehaviorPool narrows the group's input count to uint16 to size each output position's accumulator, then
    // SingleJointBehavior copies and adds the reader's full-width value rows into it. Unauthorable through the writer
    // (its count is a uint16), so refusing it turns away no real DNA.
    WideInputSpanReader craftedReader;
    const Reader* dnas[] = {&craftedReader};
    GenePool genePool{&craftedReader, dnas, 1u, GenePoolMask::JointBehavior, &memRes};
    ASSERT_EQ(Status::get(), GenePool::InvalidGenePool);
    ASSERT_TRUE(PImplExtractor<GenePool>::get(genePool)->getIsNullGenePool());
}

TEST_F(TestGenePool, OutputIndicesAtTheTopOfTheUint16SpaceAccepted) {
    // The output-index bound (max joint + 1) * 9 was narrowed to uint16, wrapping 65538 to 2 and refusing every
    // well-formed output index of a rig with more than 7281 joints.
    LargeRigReader reader;
    ASSERT_TRUE(dnaReaderDataValid(&reader));
}

TEST_F(TestGenePool, MoreSkinRowsThanVerticesRejected) {
    // The skin splice walks one skin row per vertex-weight row, and the vertex weights are sized from the vertex count
    // through the region affiliations - so skin rows past the vertex count read past those weights.
    MoreSkinRowsThanVerticesReader craftedReader;
    const Reader* dnas[] = {&craftedReader};
    GenePool genePool{&craftedReader, dnas, 1u, GenePoolMask::SkinWeights, &memRes};
    ASSERT_EQ(Status::get(), GenePool::InvalidGenePool);
    ASSERT_TRUE(PImplExtractor<GenePool>::get(genePool)->getIsNullGenePool());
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
    std::vector<char> buffer = streamContents(stream.get());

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

TEST_F(TestGenePool, VersionMismatchRejected) {
    // GenePoolImpl::load wraps EVERYTHING it deserializes in `if (signature.matches() && version.matches())`, so a
    // blob from a future (or forged) version is not read at all - load silently leaves every section default
    // constructed. A default pool trips none of isValid()'s checks (each section is empty, dnaCount is 0), and
    // FilteredInputArchive::isOk() only tracks truncation and stream state, not the signature/version verdict. The
    // caller would therefore hand back an empty pool reporting success, and a consumer that trusts the status splices
    // against nothing. The load path has to surface the mismatch.
    auto stream = pma::makeScoped<trio::MemoryStream>();
    GenePool{arch.get(), readers.data(), static_cast<std::uint16_t>(readers.size())}.dump(stream.get());

    // Layout is Signature<3> ('G','N','P') followed by ExpectedVersion's two uint16 fields, so the generation field
    // starts at byte 3. Bump it to a value this build does not expect.
    const std::uint16_t badGeneration = 0xBEEFu;
    stream->seek(3u);
    stream->write(reinterpret_cast<const char*>(&badGeneration), sizeof(badGeneration));

    stream->seek(0u);
    auto genePool = GenePool{stream.get()};
    auto genePoolImpl = PImplExtractor<GenePool>::get(genePool);

    ASSERT_EQ(Status::get(), GenePool::InvalidGenePool);
    ASSERT_TRUE(genePoolImpl->getIsNullGenePool());
}

TEST_F(TestGenePool, OutOfRangeJointBehaviorLODRejected) {
    // isValid() validated the joint-behavior output indices but never the LOD matrix, even though accustomize() uses
    // each stored LOD as a row count into that group's output indices. JointGroup-1 holds LODs {5, 5, 5} over 5 output
    // indices, so 5 is the legal maximum; raising one entry to 6 overruns the group.
    auto stream = pma::makeScoped<trio::MemoryStream>();
    GenePool{arch.get(), readers.data(), static_cast<std::uint16_t>(readers.size())}.dump(stream.get());
    std::vector<char> buffer = streamContents(stream.get());

    // The stored LOD values are {10, 6, 6, 5, 5, 5} as consecutive big-endian uint16_t (the two groups' rows are
    // concatenated in the VariableWidthMatrix value buffer). That run pins the tamper without an absolute offset.
    const std::array<char, 12> needle{{0, 10, 0, 6, 0, 6, 0, 5, 0, 5, 0, 5}};
    auto found = std::search(buffer.begin(), buffer.end(), needle.begin(), needle.end());
    ASSERT_NE(found, buffer.end());
    ASSERT_EQ(std::search(std::next(found), buffer.end(), needle.begin(), needle.end()), buffer.end());

    // Rewrite the final 5 to 6, one past JointGroup-1's output-index count.
    const auto lastElementOffset = static_cast<std::uint64_t>(std::distance(buffer.begin(), found) + 10);
    const std::array<char, 2> tampered{{0, 6}};
    stream->seek(lastElementOffset);
    stream->write(tampered.data(), tampered.size());

    stream->seek(0u);
    auto genePool = GenePool{stream.get()};
    auto genePoolImpl = PImplExtractor<GenePool>::get(genePool);

    ASSERT_EQ(Status::get(), GenePool::InvalidGenePool);
    ASSERT_TRUE(genePoolImpl->getIsNullGenePool());
}

TEST_F(TestGenePool, MeshBlockRowCountMismatchRejected) {
    // NeutralMeshPool stores each mesh as a (blockCount x dnaCount) matrix that serializes as rows, columns, values.
    // Swapping rows and columns keeps the element count -- and therefore Matrix2D::size() -- identical, so a validator
    // comparing size() against the required block count accepts the blob while getDNAVertexPosition() indexes row
    // vertexIndex / 16. The canonical meshes hold 21 vertices, i.e. 2 blocks, so vertices 16..20 land on row 1 of a
    // matrix that now claims a single row.
    auto stream = pma::makeScoped<trio::MemoryStream>();
    GenePool{arch.get(), readers.data(), static_cast<std::uint16_t>(readers.size())}.dump(stream.get());
    std::vector<char> buffer = streamContents(stream.get());

    // rows == 2 (blocks), columns == dnaCount, then the values length 2 * dnaCount, every field a uint64_t. Every
    // canonical mesh emits this header, so the first match is some mesh's matrix - any mesh will do - while the third
    // field keeps an incidental byte run from matching. If the layout drifts the search fails loudly.
    std::vector<char> header;
    appendUInt64(header, 2u);
    appendUInt64(header, readers.size());
    appendUInt64(header, 2u * readers.size());
    auto found = std::search(buffer.begin(), buffer.end(), header.begin(), header.end());
    ASSERT_NE(found, buffer.end());

    // Claim a single row of (2 * dnaCount) columns: same element count, but one row instead of two.
    std::vector<char> swapped;
    appendUInt64(swapped, 1u);
    appendUInt64(swapped, 2u * readers.size());
    stream->seek(static_cast<std::uint64_t>(std::distance(buffer.begin(), found)));
    stream->write(swapped.data(), swapped.size());

    stream->seek(0u);
    auto genePool = GenePool{stream.get()};
    auto genePoolImpl = PImplExtractor<GenePool>::get(genePool);

    ASSERT_EQ(Status::get(), GenePool::InvalidGenePool);
    ASSERT_TRUE(genePoolImpl->getIsNullGenePool());
}

TEST_F(TestGenePool, OversizedContainerRejected) {
    // A declared container length far beyond the stream size would otherwise be handed straight to the allocator.
    // Every element occupies at least one byte, so boundSize() must flag the blob as malformed instead of attempting
    // a multi-gigabyte allocation. The first uint64_t size in the blob belongs to the metadata name list; overwriting
    // any stored length with 2^40 is enough to exercise the clamp.
    auto stream = pma::makeScoped<trio::MemoryStream>();
    GenePool{arch.get(), readers.data(), static_cast<std::uint16_t>(readers.size())}.dump(stream.get());

    ASSERT_GT(stream->size(), 0u);

    // Signature + version prefix the payload, so scan for the first plausible big-endian uint64_t length: a small
    // non-zero value whose high bytes are zero. That is the DNA-name count, the first container in MetaData.
    std::vector<char> buffer = streamContents(stream.get());

    std::size_t sizeOffset = buffer.size();
    for (std::size_t i = 0u; i + 8u <= buffer.size(); i++) {
        const bool highBytesZero = (buffer[i] == 0) && (buffer[i + 1] == 0) && (buffer[i + 2] == 0) && (buffer[i + 3] == 0) &&
                                   (buffer[i + 4] == 0) && (buffer[i + 5] == 0) && (buffer[i + 6] == 0);
        if (highBytesZero && (buffer[i + 7] == static_cast<char>(readers.size()))) {
            sizeOffset = i;
            break;
        }
    }
    ASSERT_NE(sizeOffset, buffer.size());

    // 2^40 elements: larger than any real stream, small enough to stay inside uint64_t unambiguously.
    const std::array<char, 8> hugeSize{{0, 0, 1, 0, 0, 0, 0, 0}};
    stream->seek(sizeOffset);
    stream->write(hugeSize.data(), hugeSize.size());

    stream->seek(0u);
    auto genePool = GenePool{stream.get()};
    auto genePoolImpl = PImplExtractor<GenePool>::get(genePool);

    ASSERT_EQ(Status::get(), GenePool::InvalidGenePool);
    ASSERT_TRUE(genePoolImpl->getIsNullGenePool());
}

TEST_F(TestGenePool, BlendShapeRowIndicesNotMonotonicRejected) {
    // BlendShapePool stores per-mesh blend-shape vertex indices as a VariableWidthMatrix, whose rowIndices and values
    // deserialize as independent arrays. Validating only the values leaves the row layout untrusted: a non-monotonic
    // rowIndices makes columnCount() underflow to a huge width, which accustomize turns into an allocation of that size
    // and a merge that reads across it. The tamper keeps every array length intact, so only the layout check can catch it.
    auto stream = pma::makeScoped<trio::MemoryStream>();
    GenePool{arch.get(), readers.data(), static_cast<std::uint16_t>(readers.size())}.dump(stream.get());
    std::vector<char> buffer = streamContents(stream.get());

    // vertexIndices is a Vector<VariableWidthMatrix<uint32_t>> serialized as: mesh count, then per mesh the rowIndices
    // array (length, then one StoredIndex per entry) followed by the values array. The section therefore opens with
    // the meshCount length, the rowIndices length (blendShapeCount + 1), then rowIndices[0] which is always 0. That
    // triple identifies the matrix; if the layout drifts the search fails loudly.
    std::vector<char> header;
    appendUInt64(header, canonical::meshCount);
    appendUInt64(header, canonical::blendShapeCount + 1u);
    appendUInt64(header, 0u);
    auto found = std::search(buffer.begin(), buffer.end(), header.begin(), header.end());
    ASSERT_NE(found, buffer.end());

    // Overwrite rowIndices[1] (the entry right after the zero) with a value above the final row index, breaking the
    // monotonic partition while leaving all array lengths untouched.
    const auto rowIndexOneOffset = static_cast<std::size_t>(std::distance(buffer.begin(), found)) + header.size();
    std::vector<char> nonMonotonic;
    appendUInt64(nonMonotonic, 0xFFFFu);
    ASSERT_LE(rowIndexOneOffset + nonMonotonic.size(), buffer.size());
    stream->seek(static_cast<std::uint64_t>(rowIndexOneOffset));
    stream->write(nonMonotonic.data(), nonMonotonic.size());

    stream->seek(0u);
    auto genePool = GenePool{stream.get()};
    auto genePoolImpl = PImplExtractor<GenePool>::get(genePool);

    ASSERT_EQ(Status::get(), GenePool::InvalidGenePool);
    ASSERT_TRUE(genePoolImpl->getIsNullGenePool());
}

TEST_F(TestGenePool, BlendShapeBucketOffABlockBoundaryRejected) {
    // The blend-shape splicer loads and stores each bucket's block through aligned vector operations at the bucket's
    // vertex index. A bucket moved one vertex past a block boundary still fits the padded vertex count, so only the
    // boundary check refuses it.
    auto stream = pma::makeScoped<trio::MemoryStream>();
    GenePool{arch.get(), readers.data(), static_cast<std::uint16_t>(readers.size())}.dump(stream.get());
    std::vector<char> buffer = streamContents(stream.get());

    // bucketVertexIndices is a Vector<uint32_t> serialized as its length, then one big-endian uint32_t per bucket; the
    // first blend shape's buckets start at vertices 0, 4 and 8. If the layout drifts the search fails loudly.
    std::vector<char> header;
    appendUInt64(header, canonical::expectedBlendShapePoolBucketVertexIndices.size());
    const char firstBuckets[] = {0, 0, 0, 0, 0, 0, 0, 4, 0, 0, 0, 8};
    header.insert(header.end(), firstBuckets, firstBuckets + sizeof(firstBuckets));
    auto found = std::search(buffer.begin(), buffer.end(), header.begin(), header.end());
    ASSERT_NE(found, buffer.end());

    // The second bucket moves from vertex 4 to vertex 5: the low byte of its big-endian index.
    const auto secondBucketLowByteOffset =
        static_cast<std::size_t>(std::distance(buffer.begin(), found)) + sizeof(std::uint64_t) + 7u;
    const char offBoundary = 5;
    stream->seek(static_cast<std::uint64_t>(secondBucketLowByteOffset));
    stream->write(&offBoundary, 1u);

    stream->seek(0u);
    auto genePool = GenePool{stream.get()};
    auto genePoolImpl = PImplExtractor<GenePool>::get(genePool);

    ASSERT_EQ(Status::get(), GenePool::InvalidGenePool);
    ASSERT_TRUE(genePoolImpl->getIsNullGenePool());
}

TEST_F(TestGenePool, MeshBlockShapeExceedingValuesRejected) {
    // Matrix2D serializes rows, columns and values as three independent fields, and rowAt() offsets by
    // index * columns with no relation to values.size(). Inflating only the column count therefore leaves every
    // array length in the blob intact while making the declared shape describe far more elements than are stored,
    // so any row past the first reads off the end. Only Matrix2D::hasValidShape() catches this.
    auto stream = pma::makeScoped<trio::MemoryStream>();
    GenePool{arch.get(), readers.data(), static_cast<std::uint16_t>(readers.size())}.dump(stream.get());
    std::vector<char> buffer = streamContents(stream.get());

    // Same mesh-matrix header as MeshBlockRowCountMismatchRejected: rows == 2 (blocks), columns == dnaCount, values
    // length 2 * dnaCount.
    std::vector<char> header;
    appendUInt64(header, 2u);
    appendUInt64(header, readers.size());
    appendUInt64(header, 2u * readers.size());
    auto found = std::search(buffer.begin(), buffer.end(), header.begin(), header.end());
    ASSERT_NE(found, buffer.end());

    // Keep rows == 2 but claim 200 columns. values still holds 2 * dnaCount blocks, so rowAt(1) points past the end.
    std::vector<char> inflated;
    appendUInt64(inflated, 2u);
    appendUInt64(inflated, 200u);
    stream->seek(static_cast<std::uint64_t>(std::distance(buffer.begin(), found)));
    stream->write(inflated.data(), inflated.size());

    stream->seek(0u);
    auto genePool = GenePool{stream.get()};
    auto genePoolImpl = PImplExtractor<GenePool>::get(genePool);

    ASSERT_EQ(Status::get(), GenePool::InvalidGenePool);
    ASSERT_TRUE(genePoolImpl->getIsNullGenePool());
}

TEST_F(TestGenePool, MaskedPoolRoundTripsThroughStream) {
    // Loading under a mask leaves the skipped pools default-constructed, so their matrices are legitimately empty
    // while the metadata DNA count stays non-zero. A validator that requires every matrix to be dnaCount columns
    // wide therefore rejects a blob this library just produced. Every mask must survive dump -> reload.
    const GenePoolMask masks[] = {GenePoolMask::All,
                                  GenePoolMask::NeutralMeshes,
                                  GenePoolMask::BlendShapes,
                                  GenePoolMask::SkinWeights,
                                  GenePoolMask::NeutralJoints,
                                  GenePoolMask::JointBehavior};
    for (const auto mask : masks) {
        auto stream = pma::makeScoped<trio::MemoryStream>();
        GenePool{arch.get(), readers.data(), static_cast<std::uint16_t>(readers.size()), mask}.dump(stream.get());
        stream->seek(0u);
        auto reloaded = GenePool{stream.get()};
        auto reloadedImpl = PImplExtractor<GenePool>::get(reloaded);
        ASSERT_TRUE(Status::isOk());
        ASSERT_FALSE(reloadedImpl->getIsNullGenePool());
    }
}

}  // namespace gs4

#ifdef _MSC_VER
    #pragma warning(pop)
#endif
