// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "gstests/Assertions.h"
#include "gstests/Defs.h"
#include "gstests/FixtureReader.h"
#include "gstests/splicedata/MockedRegionAffiliationReader.h"
#include "gstests/splicedata/genepool/TestPool.h"

#include "genesplicer/GeneSplicerDNAReaderImpl.h"
#include "genesplicer/GeneSplicerImpl.h"
#include "genesplicer/TypeDefs.h"
#include "genesplicer/splicedata/SpliceData.h"
#include "genesplicer/splicedata/genepool/GenePoolImpl.h"
#include "genesplicer/types/Aliases.h"
#include "genesplicer/types/PImplExtractor.h"
#include "pma/ScopedPtr.h"

#ifdef _MSC_VER
    #pragma warning(push)
    #pragma warning(disable : 4365 4987)
#endif
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdlib>
#include <iterator>
#include <memory>
#include <string>
#include <vector>
#ifdef _MSC_VER
    #pragma warning(pop)
#endif

namespace gs4 {

namespace {

using FixtureReaderPtr = ScopedPtr<FixtureReader>;

// Allowed delta between floating point test results
constexpr float threshold = 0.0001f;

// A fixture DNA whose blend shape targets hold either no delta, or a zero delta at every vertex the archetype's move.
class StillBlendShapesReader : public FixtureReader {
public:
    enum class Deltas {
        Absent,
        Zero
    };

    StillBlendShapesReader(std::uint16_t dnaIndex_, Deltas deltas_) :
        FixtureReader{dnaIndex_},
        deltas{deltas_},
        archetypeReader{static_cast<std::uint16_t>(FixtureReader::archetype)},
        zeros{} {
        std::size_t longest = 0u;
        for (std::uint16_t meshIdx = 0u; meshIdx < archetypeReader.getMeshCount(); ++meshIdx) {
            for (std::uint16_t bsIdx = 0u; bsIdx < archetypeReader.getBlendShapeTargetCount(meshIdx); ++bsIdx) {
                longest = std::max(longest, archetypeReader.getBlendShapeTargetVertexIndices(meshIdx, bsIdx).size());
            }
        }
        zeros.resize(longest);
    }

    std::uint32_t getBlendShapeTargetDeltaCount(std::uint16_t meshIndex, std::uint16_t blendShapeTargetIndex) const override {
        return static_cast<std::uint32_t>(getBlendShapeTargetVertexIndices(meshIndex, blendShapeTargetIndex).size());
    }

    dna::Delta getBlendShapeTargetDelta(std::uint16_t /*unused*/,
                                        std::uint16_t /*unused*/,
                                        std::uint32_t /*unused*/) const override {
        return {};
    }

    ConstArrayView<float> getBlendShapeTargetDeltaXs(std::uint16_t meshIndex,
                                                     std::uint16_t blendShapeTargetIndex) const override {
        return ConstArrayView<float>{zeros.data(), getBlendShapeTargetVertexIndices(meshIndex, blendShapeTargetIndex).size()};
    }

    ConstArrayView<float> getBlendShapeTargetDeltaYs(std::uint16_t meshIndex,
                                                     std::uint16_t blendShapeTargetIndex) const override {
        return getBlendShapeTargetDeltaXs(meshIndex, blendShapeTargetIndex);
    }

    ConstArrayView<float> getBlendShapeTargetDeltaZs(std::uint16_t meshIndex,
                                                     std::uint16_t blendShapeTargetIndex) const override {
        return getBlendShapeTargetDeltaXs(meshIndex, blendShapeTargetIndex);
    }

    ConstArrayView<std::uint32_t> getBlendShapeTargetVertexIndices(std::uint16_t meshIndex,
                                                                   std::uint16_t blendShapeTargetIndex) const override {
        if (deltas == Deltas::Absent) {
            return {};
        }
        return archetypeReader.getBlendShapeTargetVertexIndices(meshIndex, blendShapeTargetIndex);
    }

private:
    Deltas deltas;
    FixtureReader archetypeReader;
    std::vector<float> zeros;
};

}  // namespace

class TestGeneSplicer : public ::testing::TestWithParam<CalculationType> {
public:
    void SetUp() override {

        for (std::uint16_t dnaIdx = 0u; dnaIdx < canonical::dnaCount - 1u; ++dnaIdx) {
            smartDNAPtrs.push_back(makeScoped<FixtureReader>(dnaIdx));
        }
        for (std::uint16_t dnaIdx = 0u; dnaIdx < canonical::dnaCount - 1u; ++dnaIdx) {
            dnaRawPtrs.push_back(smartDNAPtrs[dnaIdx].get());
        }

        archetype = makeScoped<FixtureReader>(static_cast<std::uint16_t>(FixtureReader::archetype));
        output = ScopedPtr<GeneSplicerDNAReader>(GeneSplicerDNAReader::create(archetype.get(), &memRes));
        expected = makeScoped<FixtureReader>(static_cast<std::uint16_t>(FixtureReader::expected));
        regionAffiliations.reset(new MockedRegionAffiliationReader{});
        Vector<GenePoolMask> poolMasks{GenePoolMask::NeutralMeshes,
                                       GenePoolMask::BlendShapes,
                                       GenePoolMask::SkinWeights,
                                       GenePoolMask::NeutralJoints,
                                       GenePoolMask::JointBehavior};
        spliceData = SpliceData{&memRes};
        for (auto genePoolMask : poolMasks) {
            genePools.emplace_back(makeScoped<GenePool>(archetype.get(),
                                                        dnaRawPtrs.data(),
                                                        static_cast<std::uint16_t>(dnaRawPtrs.size()),
                                                        genePoolMask,
                                                        &memRes));
            auto poolName = std::to_string(static_cast<std::uint32_t>(genePoolMask));
            spliceData.registerGenePool(poolName.c_str(), regionAffiliations.get(), genePools.back().get());
            auto poolParams = spliceData.getPoolParams(poolName.c_str());
            poolParams->setSpliceWeights(0u,
                                         canonical::spliceWeights.data(),
                                         static_cast<std::uint32_t>(canonical::spliceWeights.size()));
        }
        spliceData.setBaseArchetype(archetype.get());
    }

protected:
    AlignedMemoryResource memRes;
    Vector<FixtureReaderPtr> smartDNAPtrs;
    Vector<const Reader*> dnaRawPtrs;
    ScopedPtr<GeneSplicerDNAReader> output;
    ScopedPtr<FixtureReader> archetype;
    ScopedPtr<FixtureReader> expected;
    SpliceData spliceData;
    Vector<ScopedPtr<GenePool>> genePools;

    std::unique_ptr<MockedRegionAffiliationReader> regionAffiliations;
    GeneSplicer geneSplicer{GetParam(), &memRes};
};

TEST_P(TestGeneSplicer, NeutralMeshSplicer) {
    geneSplicer.spliceNeutralMeshes(&spliceData, output.get());
    assertNeutralMeshes(output.get(), expected.get(), threshold);
}

TEST_P(TestGeneSplicer, BlendShapeSplicer) {
    geneSplicer.spliceBlendShapes(&spliceData, output.get());
    assertBlendShapeTargets(output.get(), expected.get(), threshold);
}

TEST_P(TestGeneSplicer, DNAsWithoutBlendShapeDeltasSpliceAsDNAsWithZeroDeltas) {
    using Deltas = StillBlendShapesReader::Deltas;
    const auto poolName = std::to_string(static_cast<std::uint32_t>(GenePoolMask::BlendShapes));
    const auto dnaCount = static_cast<std::uint16_t>(dnaRawPtrs.size());

    auto spliceOver = [&](Deltas deltas, GeneSplicerDNAReader* out) {
        Vector<ScopedPtr<StillBlendShapesReader>> still;
        Vector<const Reader*> stillRawPtrs;
        for (std::uint16_t dnaIdx = 0u; dnaIdx < dnaCount; ++dnaIdx) {
            still.push_back(makeScoped<StillBlendShapesReader>(dnaIdx, deltas));
            stillRawPtrs.push_back(still.back().get());
        }
        GenePool pool{archetype.get(), stillRawPtrs.data(), dnaCount, GenePoolMask::BlendShapes, &memRes};
        SpliceData sd{&memRes};
        sd.registerGenePool(poolName.c_str(), regionAffiliations.get(), &pool);
        sd.getPoolParams(poolName.c_str())
            ->setSpliceWeights(0u, canonical::spliceWeights.data(), static_cast<std::uint32_t>(canonical::spliceWeights.size()));
        sd.setBaseArchetype(archetype.get());
        geneSplicer.spliceBlendShapes(&sd, out);
    };

    auto absent = ScopedPtr<GeneSplicerDNAReader>(GeneSplicerDNAReader::create(archetype.get(), &memRes));
    auto zero = ScopedPtr<GeneSplicerDNAReader>(GeneSplicerDNAReader::create(archetype.get(), &memRes));
    spliceOver(Deltas::Absent, absent.get());
    spliceOver(Deltas::Zero, zero.get());

    assertBlendShapeTargets(absent.get(), zero.get(), threshold);
}

TEST_P(TestGeneSplicer, JointBehaviorSplicer) {
    geneSplicer.spliceJointBehavior(&spliceData, output.get());
    assertJointBehavior(output.get(), expected.get(), threshold);
}

TEST_P(TestGeneSplicer, NeutralJointSplicer) {
    geneSplicer.spliceNeutralJoints(&spliceData, output.get());
    assertNeutralJointTranslations(output.get(), expected.get(), threshold);
    assertNeutralJointRotations(output.get(), expected.get(), threshold);
}

TEST_P(TestGeneSplicer, SkinWeightSplicer) {
    geneSplicer.spliceSkinWeights(&spliceData, output.get());
    assertSkinWeights(output.get(), expected.get(), threshold);
}

TEST_P(TestGeneSplicer, SkinWeightSplicer0Weights) {
    const Vector<float> spliceWeights = {0.0f, 0.0f, 0.0f, 0.0f};
    auto poolName = std::to_string(static_cast<std::uint32_t>(GenePoolMask::SkinWeights));
    spliceData.getPoolParams(poolName.c_str())
        ->setSpliceWeights(0u, spliceWeights.data(), static_cast<std::uint32_t>(spliceWeights.size()));
    geneSplicer.spliceSkinWeights(&spliceData, output.get());
    assertSkinWeights(output.get(), archetype.get(), threshold);
}

TEST_P(TestGeneSplicer, EmptyValueBlockNamedByOutputOffsetsRejected) {
    // SingleJointBehavior serializes outputIndexBlocks, outputOffsets and translationCount as independent fields, so a
    // blob can name an output position whose value matrix holds no rows. The splicer derives that position's block
    // count from those rows but takes the trailing remainder from the base archetype's joint group input count, so
    // endIdx = vBlockCount - (1u && vBlockRemainder) underflows to 65535 and stores far past the group's values. Only
    // the load-time check can refuse it; the splice loop itself must stay free of per-block validation.
    auto stream = pma::makeScoped<trio::MemoryStream>();
    GenePool{archetype.get(),
             dnaRawPtrs.data(),
             static_cast<std::uint16_t>(dnaRawPtrs.size()),
             GenePoolMask::JointBehavior,
             &memRes}
        .dump(stream.get());

    std::vector<char> buffer = streamContents(stream.get());

    // A used output position holds ceil(inputCount / 16) == 1 block row, dnaCount columns and dnaCount stored blocks:
    // two StoredIndex dimensions followed by the values array length. Matching all three fields pins the search to a
    // joint's value matrix rather than any incidental run of bytes.
    std::vector<char> header;
    appendUInt64(header, 1u);
    appendUInt64(header, dnaRawPtrs.size());
    appendUInt64(header, dnaRawPtrs.size());

    // Zero only the row count of the first used block. Every array length in the blob is left intact, so no length
    // check can catch this - the declared shape is the only thing that changed.
    auto found = std::search(buffer.begin(), buffer.end(), header.begin(), header.end());
    ASSERT_NE(found, buffer.end());
    std::vector<char> zeroRows;
    appendUInt64(zeroRows, 0u);
    stream->seek(static_cast<std::uint64_t>(std::distance(buffer.begin(), found)));
    stream->write(zeroRows.data(), zeroRows.size());

    stream->seek(0u);
    auto tamperedPool = GenePool{stream.get()};
    ASSERT_EQ(Status::get(), GenePool::InvalidGenePool);
    ASSERT_TRUE(PImplExtractor<GenePool>::get(tamperedPool)->getIsNullGenePool());
}

TEST_P(TestGeneSplicer, JointGroupNamingOutputsWithoutInputsIsInert) {
    // A joint group's value matrix is outputIndices x inputIndices, so a group naming outputs while declaring no
    // inputs holds no rows. That is legal, inert DNA, not malformed: the pool leaves those output positions unnamed
    // rather than sizing an empty block for them (SingleJointBehavior::setValues), and a pool is refused only as a
    // PAIRING, when it would target such a group as its splice destination - the splicer would otherwise store whole
    // 16-float blocks into a buffer with no rows. Neither reader may be refused on its own.
    class SharedJointReader : public FixtureReader {
    public:
        explicit SharedJointReader(std::uint16_t dnaIdx) :
            FixtureReader{dnaIdx} {
        }

        // Group 1 normally covers joint 2 (output indices 19-23) and declares inputs {4, 5}. Point it at joint 1's
        // output index 9 as well, and strip its inputs.
        ConstArrayView<std::uint16_t> getJointGroupJointIndices(std::uint16_t jointGroupIndex) const override {
            if (jointGroupIndex == 1u) {
                return {sharedJointIndices.data(), sharedJointIndices.size()};
            }
            return FixtureReader::getJointGroupJointIndices(jointGroupIndex);
        }

        ConstArrayView<std::uint16_t> getJointGroupOutputIndices(std::uint16_t jointGroupIndex) const override {
            if (jointGroupIndex == 1u) {
                return {sharedOutputIndices.data(), sharedOutputIndices.size()};
            }
            return FixtureReader::getJointGroupOutputIndices(jointGroupIndex);
        }

        ConstArrayView<std::uint16_t> getJointGroupInputIndices(std::uint16_t jointGroupIndex) const override {
            if (jointGroupIndex == 1u) {
                return {};
            }
            return FixtureReader::getJointGroupInputIndices(jointGroupIndex);
        }

        // Each LOD is a one-past-end row count into the group's output indices, so it has to follow the shortened list.
        ConstArrayView<std::uint16_t> getJointGroupLODs(std::uint16_t jointGroupIndex) const override {
            if (jointGroupIndex == 1u) {
                return {sharedLODs.data(), sharedLODs.size()};
            }
            return FixtureReader::getJointGroupLODs(jointGroupIndex);
        }

    private:
        std::array<std::uint16_t, 2u> sharedJointIndices{{1u, 2u}};
        std::array<std::uint16_t, 2u> sharedOutputIndices{{9u, 19u}};
        std::array<std::uint16_t, 3u> sharedLODs{{2u, 2u, 2u}};
    };

    auto craftedArchetype = makeScoped<SharedJointReader>(static_cast<std::uint16_t>(FixtureReader::archetype));
    auto crafted = makeScoped<SharedJointReader>(static_cast<std::uint16_t>(0u));
    const Reader* craftedDNAs[] = {crafted.get()};
    auto genePool = GenePool{craftedArchetype.get(), craftedDNAs, 1u, GenePoolMask::JointBehavior, &memRes};
    ASSERT_TRUE(Status::isOk());
    auto impl = PImplExtractor<GenePool>::get(genePool);
    ASSERT_FALSE(impl->getIsNullGenePool());
    // Joint 1 keeps the positions group 0 (inputs {1, 2}) gives it - outputs 10 and 12 - while output 9, which only the
    // input-less group names, stays unnamed; joint 2 is named by that group alone, so it has no positions at all.
    const auto jointValues = impl->getJointBehaviorValues();
    const std::array<std::uint8_t, 2u> expectedJoint1Offsets{{1u, 3u}};
    ASSERT_ELEMENTS_AND_SIZE_EQ(jointValues[1u].getOutputOffsets(), expectedJoint1Offsets);
    ASSERT_EQ(jointValues[2u].getOutputOffsets().size(), 0u);

    // As a base archetype the reader is accepted too. Its group 1 owns joint 1 with no inputs, so a pool that carries
    // values for joint 1 has nowhere to write them: that pairing, and only that pairing, is refused.
    SpliceData craftedSpliceData{&memRes};
    craftedSpliceData.setBaseArchetype(craftedArchetype.get());
    ASSERT_TRUE(Status::isOk());
    craftedSpliceData.registerGenePool("inert", regionAffiliations.get(), &genePool);
    ASSERT_EQ(Status::get(), SpliceData::IncompatibleGenePool);
    ASSERT_EQ(craftedSpliceData.getPoolParams("inert"), nullptr);
    geneSplicer.spliceJointBehavior(&craftedSpliceData, output.get());
}

// The six neutral joint arrays deserialize independently and RawNeutralJoints copies each at its own length, so the
// lengths must match exactly - a one-sided bound leaves one of two faults open. An OVERSIZED lane overflows the
// destination constructWithPadding sized from xs (safeCopy drops its bound outside old MSVC), which is the write the
// fuzzer found; an UNDERSIZED lane is read past its end by toWorldSpace, which bounds on translations.xs.size().
// Every lane here still satisfies the older >= jointCount screen, and RawVector3Vector::size() only asserts the
// match, so nothing catches either one under NDEBUG.
template<bool Oversized>
class MismatchedRotationReader : public FixtureReader {
public:
    explicit MismatchedRotationReader(std::uint16_t dnaIdx) :
        FixtureReader{dnaIdx} {
    }

    ConstArrayView<float> getNeutralJointRotationZs() const override {
        if (Oversized) {
            return {rotations.data(), rotations.size()};
        }
        return {};
    }

private:
    std::array<float, 64u> rotations{};
};

using OversizedRotationReader = MismatchedRotationReader<true>;
using UndersizedRotationReader = MismatchedRotationReader<false>;

template<typename TReader>
static void assertMismatchedNeutralJointsRefused(MemoryResource* memRes) {
    auto craftedArchetype = makeScoped<TReader>(static_cast<std::uint16_t>(FixtureReader::archetype));
    auto crafted = makeScoped<TReader>(static_cast<std::uint16_t>(0u));
    const Reader* craftedDNAs[] = {crafted.get()};
    auto genePool = GenePool{craftedArchetype.get(), craftedDNAs, 1u, GenePoolMask::NeutralJoints, memRes};
    ASSERT_EQ(Status::get(), GenePool::InvalidGenePool);
    ASSERT_TRUE(PImplExtractor<GenePool>::get(genePool)->getIsNullGenePool());

    // setBaseArchetype runs the same RawGenes::set path and feeds the splicer directly, so it must refuse it too -
    // otherwise the splicer pads a destination from one lane and copies another lane's full extent into it.
    SpliceData craftedSpliceData{memRes};
    craftedSpliceData.setBaseArchetype(craftedArchetype.get());
    ASSERT_EQ(Status::get(), SpliceData::InvalidBaseArchetype);
}

TEST_P(TestGeneSplicer, OversizedNeutralJointRotationsRejectedFromDNA) {
    assertMismatchedNeutralJointsRefused<OversizedRotationReader>(&memRes);
}

TEST_P(TestGeneSplicer, UndersizedNeutralJointRotationsRejectedFromDNA) {
    assertMismatchedNeutralJointsRefused<UndersizedRotationReader>(&memRes);
}

// BlendShapeDeltasFactory returns empty deltas when no DNA contributes a single blend-shape vertex index, yet
// fillVertexIndices still gives every target a row - so getBlendShapeTargetCount() stays nonzero, the splicer's
// per-mesh predicate accepts the mesh, and BlendShapeSplicer.cpp:123 dereferences a bucketOffsets row that does not
// exist (a null row pointer, not merely an overread). Nothing in the per-reader screen sees this: each reader is
// individually well-formed and the shape only exists once the pool combines them, which is why construction from
// readers has to run the same structural check the stream path runs.
class EmptyBlendShapeTargetReader : public FixtureReader {
public:
    explicit EmptyBlendShapeTargetReader(std::uint16_t dnaIdx) :
        FixtureReader{dnaIdx} {
    }

    ConstArrayView<std::uint32_t> getBlendShapeTargetVertexIndices(std::uint16_t, std::uint16_t) const override {
        return {};
    }

    ConstArrayView<float> getBlendShapeTargetDeltaXs(std::uint16_t, std::uint16_t) const override {
        return {};
    }

    ConstArrayView<float> getBlendShapeTargetDeltaYs(std::uint16_t, std::uint16_t) const override {
        return {};
    }

    ConstArrayView<float> getBlendShapeTargetDeltaZs(std::uint16_t, std::uint16_t) const override {
        return {};
    }
};

// A joint group's value row is sliced per output index at the width of that reader's OWN input index count, but
// JointBehaviorPool sizes the accumulator from the ARCHETYPE's count and then adds each DNA's slice into it
// elementwise. A DNA declaring MORE inputs than the archetype hands setValues a longer view than the accumulator it
// writes through, overflowing it. Neither reader is individually malformed - each one's values cover its own
// outputs x inputs - so only the pairwise gate can see it.
class WiderInputsReader : public FixtureReader {
public:
    explicit WiderInputsReader(std::uint16_t dnaIdx) :
        FixtureReader{dnaIdx} {
    }

    ConstArrayView<std::uint16_t> getJointGroupInputIndices(std::uint16_t jointGroupIndex) const override {
        if (jointGroupIndex == 0u) {
            return {wideInputs.data(), wideInputs.size()};
        }
        return FixtureReader::getJointGroupInputIndices(jointGroupIndex);
    }

    // Keep the reader self-consistent: values must still cover outputs x inputs, or the per-reader screen refuses it
    // first and the pairwise gap goes untested.
    ConstArrayView<float> getJointGroupValues(std::uint16_t jointGroupIndex) const override {
        if (jointGroupIndex == 0u) {
            return {wideValues.data(), wideValues.size()};
        }
        return FixtureReader::getJointGroupValues(jointGroupIndex);
    }

private:
    std::array<std::uint16_t, 8u> wideInputs{{0u, 1u, 2u, 3u, 4u, 5u, 6u, 7u}};
    std::array<float, 8u * 32u> wideValues{};
};

// A valid empty base mesh must not admit a pool section omitted by its load mask.
class ZeroVertexMeshReader : public FixtureReader {
public:
    explicit ZeroVertexMeshReader(std::uint16_t dnaIdx) :
        FixtureReader{dnaIdx} {
    }

    // Self-consistent: the count agrees with the (empty) arrays, and a mesh with no vertices carries no blend shape
    // targets and no skin weights either. Anything less and dnaReaderDataValid refuses it as malformed before the
    // scenario under test is reached.
    std::uint32_t getVertexPositionCount(std::uint16_t) const override {
        return 0u;
    }

    ConstArrayView<float> getVertexPositionXs(std::uint16_t) const override {
        return {};
    }

    ConstArrayView<float> getVertexPositionYs(std::uint16_t) const override {
        return {};
    }

    ConstArrayView<float> getVertexPositionZs(std::uint16_t) const override {
        return {};
    }

    std::uint16_t getBlendShapeTargetCount(std::uint16_t) const override {
        return 0u;
    }

    std::uint32_t getSkinWeightsCount(std::uint16_t) const override {
        return 0u;
    }
};

TEST_P(TestGeneSplicer, MaskedPoolWithZeroCountBaseArchetypeMesh) {
    auto zeroArch = makeScoped<ZeroVertexMeshReader>(static_cast<std::uint16_t>(FixtureReader::archetype));
    auto zeroOutput = ScopedPtr<GeneSplicerDNAReader>(GeneSplicerDNAReader::create(zeroArch.get(), &memRes));
    SpliceData sd{&memRes};
    sd.setBaseArchetype(zeroArch.get());
    // The archetype is well formed, so it must be accepted - the bug is the pairing, not the reader.
    ASSERT_TRUE(Status::isOk());

    // genePools[4] is the JointBehavior-masked pool (see SetUp's poolMasks order): no neutral mesh, blend shape or
    // skin weight rows at all.
    auto poolName = std::to_string(static_cast<std::uint32_t>(GenePoolMask::JointBehavior));
    sd.registerGenePool(poolName.c_str(), regionAffiliations.get(), genePools[4].get());
    auto* poolParams = sd.getPoolParams(poolName.c_str());
    ASSERT_NE(poolParams, nullptr);
    poolParams->setSpliceWeights(0u,
                                 canonical::spliceWeights.data(),
                                 static_cast<std::uint32_t>(canonical::spliceWeights.size()));

    geneSplicer.spliceNeutralMeshes(&sd, zeroOutput.get());
    geneSplicer.spliceSkinWeights(&sd, zeroOutput.get());
    for (std::uint16_t meshIdx = 0u; meshIdx < zeroOutput->getMeshCount(); ++meshIdx) {
        EXPECT_EQ(zeroOutput->getVertexPositionCount(meshIdx), 0u);
        EXPECT_EQ(zeroOutput->getSkinWeightsCount(meshIdx), 0u);
    }
}

// A base archetype of another mesh size than the suite's: every mesh reports vertexCount vertices and hands out
// position views of the given lengths, with no blend shape delta and no skin row past the count. Self-consistent, so
// dnaReaderDataValid accepts it, where every view is the count long.
class ResizedMeshReader : public FixtureReader {
public:
    ResizedMeshReader(std::uint16_t dnaIdx, std::uint32_t vertexCount_, const std::array<std::uint32_t, 3u>& viewLengths_) :
        FixtureReader{dnaIdx},
        vertexCount{vertexCount_},
        viewLengths(viewLengths_),
        positions(*std::max_element(viewLengths_.begin(), viewLengths_.end())) {
    }

    ResizedMeshReader(std::uint16_t dnaIdx, std::uint32_t vertexCount_) :
        ResizedMeshReader{dnaIdx, vertexCount_, {{vertexCount_, vertexCount_, vertexCount_}}} {
    }

    std::uint32_t getVertexPositionCount(std::uint16_t) const override {
        return vertexCount;
    }

    dna::Position getVertexPosition(std::uint16_t, std::uint32_t) const override {
        return {};
    }

    ConstArrayView<float> getVertexPositionXs(std::uint16_t) const override {
        return {positions.data(), viewLengths[0]};
    }

    ConstArrayView<float> getVertexPositionYs(std::uint16_t) const override {
        return {positions.data(), viewLengths[1]};
    }

    ConstArrayView<float> getVertexPositionZs(std::uint16_t) const override {
        return {positions.data(), viewLengths[2]};
    }

    std::uint32_t getBlendShapeTargetDeltaCount(std::uint16_t, std::uint16_t) const override {
        return 0u;
    }

    ConstArrayView<float> getBlendShapeTargetDeltaXs(std::uint16_t, std::uint16_t) const override {
        return {};
    }

    ConstArrayView<float> getBlendShapeTargetDeltaYs(std::uint16_t, std::uint16_t) const override {
        return {};
    }

    ConstArrayView<float> getBlendShapeTargetDeltaZs(std::uint16_t, std::uint16_t) const override {
        return {};
    }

    ConstArrayView<std::uint32_t> getBlendShapeTargetVertexIndices(std::uint16_t, std::uint16_t) const override {
        return {};
    }

    std::uint32_t getSkinWeightsCount(std::uint16_t meshIndex) const override {
        return std::min(FixtureReader::getSkinWeightsCount(meshIndex), vertexCount);
    }

    ConstArrayView<float> getSkinWeightsValues(std::uint16_t meshIndex, std::uint32_t vertexIndex) const override {
        if (vertexIndex < getSkinWeightsCount(meshIndex)) {
            return FixtureReader::getSkinWeightsValues(meshIndex, vertexIndex);
        }
        return {};
    }

    ConstArrayView<std::uint16_t> getSkinWeightsJointIndices(std::uint16_t meshIndex, std::uint32_t vertexIndex) const override {
        if (vertexIndex < getSkinWeightsCount(meshIndex)) {
            return FixtureReader::getSkinWeightsJointIndices(meshIndex, vertexIndex);
        }
        return {};
    }

private:
    std::uint32_t vertexCount;
    std::array<std::uint32_t, 3u> viewLengths;
    std::vector<float> positions;
};

// A resized base archetype whose every blend shape target states the given vertex indices and, on each axis, the given
// deltas.
class StatedDeltasReader : public ResizedMeshReader {
public:
    StatedDeltasReader(std::uint16_t dnaIdx,
                       std::uint32_t vertexCount_,
                       std::vector<std::uint32_t> indices_,
                       std::vector<float> deltas_) :
        ResizedMeshReader{dnaIdx, vertexCount_},
        indices(std::move(indices_)),
        deltas(std::move(deltas_)) {
    }

    std::uint32_t getBlendShapeTargetDeltaCount(std::uint16_t, std::uint16_t) const override {
        return static_cast<std::uint32_t>(indices.size());
    }

    ConstArrayView<float> getBlendShapeTargetDeltaXs(std::uint16_t, std::uint16_t) const override {
        return {deltas.data(), deltas.size()};
    }

    ConstArrayView<float> getBlendShapeTargetDeltaYs(std::uint16_t, std::uint16_t) const override {
        return {deltas.data(), deltas.size()};
    }

    ConstArrayView<float> getBlendShapeTargetDeltaZs(std::uint16_t, std::uint16_t) const override {
        return {deltas.data(), deltas.size()};
    }

    ConstArrayView<std::uint32_t> getBlendShapeTargetVertexIndices(std::uint16_t, std::uint16_t) const override {
        return {indices.data(), indices.size()};
    }

private:
    std::vector<std::uint32_t> indices;
    std::vector<float> deltas;
};

// Every blend shape target a reader holds as one byte image: counts, vertex indices and deltas as stored.
std::vector<char> blendShapeTargetBytes(const Reader* reader) {
    std::vector<char> bytes;
    const auto append = [&bytes](const void* data, std::size_t size) {
        if (size != 0u) {
            const auto first = static_cast<const char*>(data);
            bytes.insert(bytes.end(), first, first + size);
        }
    };
    const std::uint16_t meshCount = reader->getMeshCount();
    append(&meshCount, sizeof(meshCount));
    for (std::uint16_t meshIdx = 0u; meshIdx < meshCount; ++meshIdx) {
        const std::uint16_t targetCount = reader->getBlendShapeTargetCount(meshIdx);
        append(&targetCount, sizeof(targetCount));
        for (std::uint16_t bsIdx = 0u; bsIdx < targetCount; ++bsIdx) {
            const auto indices = reader->getBlendShapeTargetVertexIndices(meshIdx, bsIdx);
            const std::size_t indexCount = indices.size();
            append(&indexCount, sizeof(indexCount));
            append(indices.data(), indices.size() * sizeof(std::uint32_t));
            const ConstArrayView<float> axes[] = {reader->getBlendShapeTargetDeltaXs(meshIdx, bsIdx),
                                                  reader->getBlendShapeTargetDeltaYs(meshIdx, bsIdx),
                                                  reader->getBlendShapeTargetDeltaZs(meshIdx, bsIdx)};
            for (const auto& axis : axes) {
                const std::size_t deltaCount = axis.size();
                append(&deltaCount, sizeof(deltaCount));
                append(axis.data(), axis.size() * sizeof(float));
            }
        }
    }
    return bytes;
}

TEST_P(TestGeneSplicer, PoolOfAnotherVertexCountIsLeftOutOfTheBlendShapeSplice) {
    // The blend shape splice offsets each target's delta buffers, sized from the BASE archetype's vertex count, by
    // bucket vertex indices the POOL bounds by its own. Neither side is malformed, so only the pairing can keep the
    // pool out of a mesh of another vertex count, fewer or more: the output is the output of a splice with no pool
    // registered at all, byte for byte.
    std::uint32_t poolVertexCount = 0u;
    for (std::uint16_t meshIdx = 0u; meshIdx < archetype->getMeshCount(); ++meshIdx) {
        poolVertexCount = std::max(poolVertexCount, archetype->getVertexPositionCount(meshIdx));
    }
    ASSERT_GT(poolVertexCount, 4u);
    const auto poolName = std::to_string(static_cast<std::uint32_t>(GenePoolMask::BlendShapes));
    for (const std::uint32_t vertexCount : {4u, poolVertexCount + 4u}) {
        auto resized = makeScoped<ResizedMeshReader>(static_cast<std::uint16_t>(FixtureReader::archetype), vertexCount);
        std::vector<char> spliced[2];
        for (const bool withPool : {false, true}) {
            auto resizedOutput = ScopedPtr<GeneSplicerDNAReader>(GeneSplicerDNAReader::create(resized.get(), &memRes));
            SpliceData sd{&memRes};
            sd.setBaseArchetype(resized.get());
            ASSERT_TRUE(Status::isOk());
            if (withPool) {
                sd.registerGenePool(poolName.c_str(), regionAffiliations.get(), genePools[1].get());
                auto* poolParams = sd.getPoolParams(poolName.c_str());
                ASSERT_NE(poolParams, nullptr);
                poolParams->setSpliceWeights(0u,
                                             canonical::spliceWeights.data(),
                                             static_cast<std::uint32_t>(canonical::spliceWeights.size()));
            }
            geneSplicer.spliceBlendShapes(&sd, resizedOutput.get());
            spliced[withPool ? 1u : 0u] = blendShapeTargetBytes(resizedOutput.get());
        }
        ASSERT_EQ(spliced[1], spliced[0]) << "base meshes of " << vertexCount << " vertices";
    }
}

TEST_P(TestGeneSplicer, BaseArchetypeWhosePositionViewIsNotItsVertexCountLongRefused) {
    // The vertex position count sizes the blend shape and skin weight buffers and the position views the neutral mesh,
    // so a reader with one view on either side of the count is refused before raw genes are built from it.
    const std::uint32_t viewLength = archetype->getVertexPositionCount(0u);
    ASSERT_GT(viewLength, 4u);
    for (std::size_t axis = 0u; axis < 3u; ++axis) {
        for (const std::uint32_t vertexCount : {4u, viewLength + 4u}) {
            std::array<std::uint32_t, 3u> viewLengths{{vertexCount, vertexCount, vertexCount}};
            viewLengths[axis] = viewLength;
            auto apart =
                makeScoped<ResizedMeshReader>(static_cast<std::uint16_t>(FixtureReader::archetype), vertexCount, viewLengths);
            SpliceData sd{&memRes};
            sd.setBaseArchetype(apart.get());
            ASSERT_EQ(Status::get(), SpliceData::InvalidBaseArchetype)
                << "count " << vertexCount << ", view " << axis << " of " << viewLength;
        }
    }
}

TEST_P(TestGeneSplicer, BlendShapeTargetIndicesOutOfOrderSpliceAsTheirAscendingTwin) {
    // The splice compacts each target's dense deltas in place by its vertex indices, which a reader only bounds: stated
    // descending and twice over, more of them than the mesh has vertices, they give the output of the reader that
    // states the same deltas once and ascending, byte for byte.
    const auto archetypeIndex = static_cast<std::uint16_t>(FixtureReader::archetype);
    auto outOfOrder = makeScoped<StatedDeltasReader>(archetypeIndex,
                                                     4u,
                                                     std::vector<std::uint32_t>{3u, 3u, 2u, 2u, 1u, 0u},
                                                     std::vector<float>{6.0f, 5.0f, 4.0f, 3.0f, 2.0f, 1.0f});
    auto ascending = makeScoped<StatedDeltasReader>(archetypeIndex,
                                                    4u,
                                                    std::vector<std::uint32_t>{0u, 1u, 2u, 3u},
                                                    std::vector<float>{1.0f, 2.0f, 3.0f, 5.0f});
    std::vector<char> spliced[2];
    StatedDeltasReader* readers[] = {outOfOrder.get(), ascending.get()};
    for (std::size_t i = 0u; i < 2u; ++i) {
        auto out = ScopedPtr<GeneSplicerDNAReader>(GeneSplicerDNAReader::create(readers[i], &memRes));
        SpliceData sd{&memRes};
        sd.setBaseArchetype(readers[i]);
        ASSERT_TRUE(Status::isOk());
        geneSplicer.spliceBlendShapes(&sd, out.get());
        ASSERT_EQ(out->getBlendShapeTargetDeltaCount(0u, 0u), 4u);
        spliced[i] = blendShapeTargetBytes(out.get());
    }
    ASSERT_EQ(spliced[0], spliced[1]);
}

// A joint group whose LOD array is SHORTER than the descriptor's LOD count.
class ShortJointGroupLODsReader : public FixtureReader {
public:
    explicit ShortJointGroupLODsReader(std::uint16_t dnaIdx) :
        FixtureReader{dnaIdx} {
    }

    std::uint16_t getLODCount() const override {
        return 4u;  // canonical LOD arrays hold 3 entries
    }
};

TEST_P(TestGeneSplicer, ShortJointGroupLODArrayRefusedOnEveryEntryPoint) {
    auto craftedArchetype = makeScoped<ShortJointGroupLODsReader>(static_cast<std::uint16_t>(FixtureReader::archetype));
    auto crafted = makeScoped<ShortJointGroupLODsReader>(static_cast<std::uint16_t>(0u));
    const Reader* craftedDNAs[] = {crafted.get()};

    // As a pool member with a clean archetype, and as the archetype itself.
    auto memberPool = GenePool{archetype.get(), craftedDNAs, 1u, GenePoolMask::All, &memRes};
    // Both readers hold three-entry LOD arrays, so the pairwise gate is satisfied; the per-reader gate refuses the member
    // for declaring four LODs over them.
    ASSERT_EQ(Status::get(), GenePool::InvalidGenePool);
    ASSERT_TRUE(PImplExtractor<GenePool>::get(memberPool)->getIsNullGenePool());
    auto archetypePool = GenePool{craftedArchetype.get(), craftedDNAs, 1u, GenePoolMask::All, &memRes};
    ASSERT_EQ(Status::get(), GenePool::InvalidGenePool);
    ASSERT_TRUE(PImplExtractor<GenePool>::get(archetypePool)->getIsNullGenePool());

    SpliceData craftedSpliceData{&memRes};
    craftedSpliceData.setBaseArchetype(craftedArchetype.get());
    ASSERT_EQ(Status::get(), SpliceData::InvalidBaseArchetype);

    // The output reader copies whatever it is given and fills its LOD caches lazily; querying every declared LOD must
    // stay in bounds even though the arrays are short.
    auto outputReader = ScopedPtr<GeneSplicerDNAReader>(GeneSplicerDNAReader::create(craftedArchetype.get(), &memRes));
    for (std::uint16_t lod = 0u; lod < craftedArchetype->getLODCount(); ++lod) {
        (void)outputReader->getJointVariableAttributeIndices(lod);
    }
}

// A joint group's LOD array is the list of one-past-end row counts into its output indices, and JointBehaviorPool
// takes element 0 of it unconditionally to size the group's merged output row. An EMPTY LOD array therefore reads
// past the row before any value is stored, and the garbage it yields becomes the copy length for that row. The
// per-reader screen only demands the array cover getLODCount(), which an empty array trivially does when the
// descriptor declares no LODs at all.
class NoLODReader : public FixtureReader {
public:
    explicit NoLODReader(std::uint16_t dnaIdx) :
        FixtureReader{dnaIdx} {
    }

    std::uint16_t getLODCount() const override {
        return 0u;
    }

    ConstArrayView<std::uint16_t> getJointGroupLODs(std::uint16_t) const override {
        return {};
    }
};

TEST_P(TestGeneSplicer, EmptyJointGroupLODsRejectedFromDNA) {
    auto craftedArchetype = makeScoped<NoLODReader>(static_cast<std::uint16_t>(FixtureReader::archetype));
    auto crafted = makeScoped<NoLODReader>(static_cast<std::uint16_t>(0u));
    const Reader* craftedDNAs[] = {crafted.get()};
    auto genePool = GenePool{craftedArchetype.get(), craftedDNAs, 1u, GenePoolMask::JointBehavior, &memRes};
    ASSERT_EQ(Status::get(), GenePool::InvalidGenePool);
    ASSERT_TRUE(PImplExtractor<GenePool>::get(genePool)->getIsNullGenePool());
}

TEST_P(TestGeneSplicer, WiderDNAJointGroupInputsRejectedFromDNA) {
    // The archetype keeps the canonical (narrower) input count; only the DNA widens it.
    auto canonicalArchetype = makeScoped<FixtureReader>(static_cast<std::uint16_t>(FixtureReader::archetype));
    auto wide = makeScoped<WiderInputsReader>(static_cast<std::uint16_t>(0u));
    const Reader* craftedDNAs[] = {wide.get()};
    auto genePool = GenePool{canonicalArchetype.get(), craftedDNAs, 1u, GenePoolMask::JointBehavior, &memRes};
    ASSERT_EQ(Status::get(), GenePool::DNAMismatch);
    ASSERT_TRUE(PImplExtractor<GenePool>::get(genePool)->getIsNullGenePool());
}

TEST_P(TestGeneSplicer, DeltalessBlendShapeTargetsRejectedFromDNA) {
    auto craftedArchetype = makeScoped<EmptyBlendShapeTargetReader>(static_cast<std::uint16_t>(FixtureReader::archetype));
    auto crafted = makeScoped<EmptyBlendShapeTargetReader>(static_cast<std::uint16_t>(0u));
    const Reader* craftedDNAs[] = {crafted.get()};
    auto genePool = GenePool{craftedArchetype.get(), craftedDNAs, 1u, GenePoolMask::BlendShapes, &memRes};
    ASSERT_EQ(Status::get(), GenePool::InvalidGenePool);
    ASSERT_TRUE(PImplExtractor<GenePool>::get(genePool)->getIsNullGenePool());
}

// The joint behavior splice takes the row width of its destination and the size of its trailing partial block from the
// BASE archetype's joint group input count, but the number of whole 16-float blocks it stores from the POOL's value
// block rows - which the pool derived from its OWN input count. A pool declaring more inputs per group than the base
// archetype therefore stores past the end of the group's value matrix. Neither side is malformed: each reader's values
// cover its own outputs x inputs, and the pool's archetype agrees with its DNAs, so only the base-archetype-to-pool
// pairing can see it.
class WideInputsPoolReader : public FixtureReader {
public:
    static constexpr std::size_t inputCount = 32u;

    explicit WideInputsPoolReader(std::uint16_t dnaIdx) :
        FixtureReader{dnaIdx},
        wideInputIndices(inputCount),
        // Every group's values must still cover outputIndices x inputIndices, or the per-reader screen refuses this as
        // malformed before the pairing under test is reached. 16 rows covers the widest canonical output index list.
        wideValues(inputCount * 16u, 0.5f) {
        for (std::size_t i = 0u; i < wideInputIndices.size(); i++) {
            wideInputIndices[i] = static_cast<std::uint16_t>(i);
        }
    }

    ConstArrayView<std::uint16_t> getJointGroupInputIndices(std::uint16_t) const override {
        return {wideInputIndices.data(), wideInputIndices.size()};
    }

    ConstArrayView<float> getJointGroupValues(std::uint16_t) const override {
        return {wideValues.data(), wideValues.size()};
    }

private:
    std::vector<std::uint16_t> wideInputIndices;
    std::vector<float> wideValues;
};

constexpr std::size_t WideInputsPoolReader::inputCount;

// The splice loop is bounded by the base archetype's joint count - the neutral joint translation count - while the
// per-joint buffers it indexes with that counter are all sized from the pool. One extra joint on the base archetype
// side reads a 9-byte offsets row, a SingleJointBehavior and a joint weight block row past their ends, and the garbage
// row offset from the first is then scaled by an input count and written through.
class ExtraJointReader : public FixtureReader {
public:
    static constexpr std::uint16_t extraJointCount = static_cast<std::uint16_t>(canonical::jointCount + 1u);

    explicit ExtraJointReader(std::uint16_t dnaIdx) :
        FixtureReader{dnaIdx},
        translations{{axisOf(canonical::neutralJointTranslations, dnaIdx, 0u),
                      axisOf(canonical::neutralJointTranslations, dnaIdx, 1u),
                      axisOf(canonical::neutralJointTranslations, dnaIdx, 2u)}},
        rotations{{axisOf(canonical::neutralJointRotations, dnaIdx, 0u),
                   axisOf(canonical::neutralJointRotations, dnaIdx, 1u),
                   axisOf(canonical::neutralJointRotations, dnaIdx, 2u)}} {
    }

    std::uint16_t getJointCount() const override {
        return extraJointCount;
    }

    // The added joint has to be a valid joint with a valid parent, otherwise the per-reader screen refuses it.
    std::uint16_t getJointParentIndex(std::uint16_t jointIndex) const override {
        if (jointIndex >= canonical::jointCount) {
            return 0u;
        }
        return FixtureReader::getJointParentIndex(jointIndex);
    }

    Vector3 getNeutralJointTranslation(std::uint16_t index) const override {
        return {translations[0][index], translations[1][index], translations[2][index]};
    }

    ConstArrayView<float> getNeutralJointTranslationXs() const override {
        return {translations[0].data(), translations[0].size()};
    }

    ConstArrayView<float> getNeutralJointTranslationYs() const override {
        return {translations[1].data(), translations[1].size()};
    }

    ConstArrayView<float> getNeutralJointTranslationZs() const override {
        return {translations[2].data(), translations[2].size()};
    }

    Vector3 getNeutralJointRotation(std::uint16_t index) const override {
        return {rotations[0][index], rotations[1][index], rotations[2][index]};
    }

    ConstArrayView<float> getNeutralJointRotationXs() const override {
        return {rotations[0].data(), rotations[0].size()};
    }

    ConstArrayView<float> getNeutralJointRotationYs() const override {
        return {rotations[1].data(), rotations[1].size()};
    }

    ConstArrayView<float> getNeutralJointRotationZs() const override {
        return {rotations[2].data(), rotations[2].size()};
    }

private:
    // All six arrays must share a length, so extend each canonical axis by one entry.
    static std::vector<float> axisOf(const Vector<Matrix<float>>& source, std::uint16_t dnaIdx, std::size_t axis) {
        const auto& axisValues = source[dnaIdx][axis];
        std::vector<float> extended{axisValues.begin(), axisValues.end()};
        extended.resize(extraJointCount, 0.0f);
        return extended;
    }

    std::array<std::vector<float>, 3u> translations;
    std::array<std::vector<float>, 3u> rotations;
};

constexpr std::uint16_t ExtraJointReader::extraJointCount;

// Joint group 0 normally owns joints 0 and 1. Handing it joint 0 alone leaves joint 1 owned by no group at all, which
// is what makes the pool's output indices for joint 1 unresolvable against this archetype - the merge filters a pool
// group's output indices by the base group's joint indices, so they are never adopted and never mapped.
class SingleOwnerJointGroupReader : public FixtureReader {
public:
    explicit SingleOwnerJointGroupReader(std::uint16_t dnaIdx) :
        FixtureReader{dnaIdx} {
    }

    ConstArrayView<std::uint16_t> getJointGroupJointIndices(std::uint16_t jointGroupIndex) const override {
        if (jointGroupIndex == 0u) {
            return {ownedJointIndices.data(), ownedJointIndices.size()};
        }
        return FixtureReader::getJointGroupJointIndices(jointGroupIndex);
    }

    // Output indices are bounded by (max joint index + 1) * 9, and each LOD is a one-past-end row count into them, so
    // both have to follow the narrowed ownership or the reader is malformed rather than merely narrow.
    ConstArrayView<std::uint16_t> getJointGroupOutputIndices(std::uint16_t jointGroupIndex) const override {
        if (jointGroupIndex == 0u) {
            return {ownedOutputIndices.data(), ownedOutputIndices.size()};
        }
        return FixtureReader::getJointGroupOutputIndices(jointGroupIndex);
    }

    ConstArrayView<std::uint16_t> getJointGroupLODs(std::uint16_t jointGroupIndex) const override {
        if (jointGroupIndex == 0u) {
            return {ownedLODs.data(), ownedLODs.size()};
        }
        return FixtureReader::getJointGroupLODs(jointGroupIndex);
    }

private:
    std::array<std::uint16_t, 1u> ownedJointIndices{{0u}};
    std::array<std::uint16_t, 3u> ownedOutputIndices{{1u, 3u, 7u}};
    std::array<std::uint16_t, 3u> ownedLODs{{3u, 3u, 3u}};
};

// The skin weight splice takes every vertex's joint identities and influence width from the FIRST pool admitted to a
// mesh and reads every other admitted pool's weight block with them (SkinWeightMeshSplicer.cpp:72,110-115). Two pools
// built from different DNA sets have different per-vertex influence unions, so a narrower second pool is read past its
// block and an equally wide one has its weights attributed to the wrong joints. Vertex 0 here is influenced by all
// three joints, one more than any canonical vertex, which widens block 0 from two columns to three.
class WiderSkinInfluenceReader : public FixtureReader {
public:
    explicit WiderSkinInfluenceReader(std::uint16_t dnaIdx) :
        FixtureReader{dnaIdx} {
    }

    ConstArrayView<std::uint16_t> getSkinWeightsJointIndices(std::uint16_t meshIndex, std::uint32_t vertexIndex) const override {
        if (vertexIndex == 0u) {
            return {allJoints.data(), allJoints.size()};
        }
        return FixtureReader::getSkinWeightsJointIndices(meshIndex, vertexIndex);
    }

    ConstArrayView<float> getSkinWeightsValues(std::uint16_t meshIndex, std::uint32_t vertexIndex) const override {
        if (vertexIndex == 0u) {
            return {allWeights.data(), allWeights.size()};
        }
        return FixtureReader::getSkinWeightsValues(meshIndex, vertexIndex);
    }

    std::uint16_t getMaximumInfluencePerVertex(std::uint16_t) const override {
        return 3u;
    }

private:
    std::array<std::uint16_t, 3u> allJoints{{0u, 1u, 2u}};
    std::array<float, 3u> allWeights{{0.4f, 0.3f, 0.3f}};
};

TEST_P(TestGeneSplicer, PoolsWithDifferentSkinLayoutsRefused) {
    auto wideArchetype = makeScoped<WiderSkinInfluenceReader>(static_cast<std::uint16_t>(FixtureReader::archetype));
    auto wideDNA = makeScoped<WiderSkinInfluenceReader>(static_cast<std::uint16_t>(0u));
    const Reader* wideDNAs[] = {wideDNA.get()};
    auto widePool = GenePool{wideArchetype.get(), wideDNAs, 1u, GenePoolMask::SkinWeights, &memRes};
    ASSERT_TRUE(Status::isOk());

    SpliceData sd{&memRes};
    sd.setBaseArchetype(archetype.get());
    // The wider pool goes first, so it is the one whose layout the splice would read every other pool with.
    sd.registerGenePool("wide", regionAffiliations.get(), &widePool);
    ASSERT_TRUE(Status::isOk());
    auto* wideParams = sd.getPoolParams("wide");
    ASSERT_NE(wideParams, nullptr);
    wideParams->setSpliceWeights(0u, canonical::spliceWeights.data(), 2u);

    auto canonicalName = std::to_string(static_cast<std::uint32_t>(GenePoolMask::SkinWeights));
    sd.registerGenePool(canonicalName.c_str(), regionAffiliations.get(), genePools[2].get());
    ASSERT_EQ(Status::get(), SpliceData::IncompatibleGenePool);
    ASSERT_EQ(sd.getPoolParams(canonicalName.c_str()), nullptr);
    // The pool already registered is untouched by the refusal.
    ASSERT_NE(sd.getPoolParams("wide"), nullptr);

    geneSplicer.spliceSkinWeights(&sd, output.get());
}

TEST_P(TestGeneSplicer, PoolsWithDifferentSkinBlockWidthsRefused) {
    // A loaded pool carries its block dimensions as fields of their own, so two pools can agree on every vertex's
    // joint indices and still disagree on the width the splice sizes its accumulators from. Block 1 of the canonical
    // pool (vertices 16-20, one influence each) holds one column; three still passes the pool's own validation (it is
    // within the joint count), and with the wider pool first the canonical pool's block is read two columns past its
    // end. Found by the structured pool-mutation fuzz stage against the layout-only pairing check.
    GenePool source{archetype.get(),
                    dnaRawPtrs.data(),
                    static_cast<std::uint16_t>(dnaRawPtrs.size()),
                    GenePoolMask::SkinWeights,
                    &memRes};
    ASSERT_TRUE(Status::isOk());
    auto sourceImpl = static_cast<GenePoolImpl*>(PImplExtractor<GenePool>::get(source));
    WidenSkinBlock widen{3u, &memRes, 1u};
    sourceImpl->save(widen);
    auto stream = pma::makeScoped<trio::MemoryStream>();
    source.dump(stream.get());
    stream->seek(0u);
    GenePool widened{stream.get(), GenePoolMask::All, &memRes};
    ASSERT_TRUE(Status::isOk());
    ASSERT_FALSE(PImplExtractor<GenePool>::get(widened)->getIsNullGenePool());

    SpliceData sd{&memRes};
    sd.setBaseArchetype(archetype.get());
    sd.registerGenePool("widened", regionAffiliations.get(), &widened);
    ASSERT_TRUE(Status::isOk());
    auto* widenedParams = sd.getPoolParams("widened");
    ASSERT_NE(widenedParams, nullptr);
    widenedParams->setSpliceWeights(0u,
                                    canonical::spliceWeights.data(),
                                    static_cast<std::uint32_t>(canonical::spliceWeights.size()));

    auto canonicalName = std::to_string(static_cast<std::uint32_t>(GenePoolMask::SkinWeights));
    sd.registerGenePool(canonicalName.c_str(), regionAffiliations.get(), genePools[2].get());
    ASSERT_EQ(Status::get(), SpliceData::IncompatibleGenePool);
    ASSERT_EQ(sd.getPoolParams(canonicalName.c_str()), nullptr);

    geneSplicer.spliceSkinWeights(&sd, output.get());
}

TEST_P(TestGeneSplicer, PoolsWithSameSkinLayoutSpliceTogether) {
    // The counterpart: pools that agree on every vertex's joint layout are exactly the ones the splice can combine, so
    // a second pool built from the same DNA set must register alongside the fixture's and splice cleanly.
    auto second = GenePool{archetype.get(),
                           dnaRawPtrs.data(),
                           static_cast<std::uint16_t>(dnaRawPtrs.size()),
                           GenePoolMask::SkinWeights,
                           &memRes};
    ASSERT_TRUE(Status::isOk());
    spliceData.registerGenePool("second", regionAffiliations.get(), &second);
    ASSERT_TRUE(Status::isOk());
    auto* secondParams = spliceData.getPoolParams("second");
    ASSERT_NE(secondParams, nullptr);
    secondParams->setSpliceWeights(0u,
                                   canonical::spliceWeights.data(),
                                   static_cast<std::uint32_t>(canonical::spliceWeights.size()));

    geneSplicer.spliceSkinWeights(&spliceData, output.get());
    // Both pools carry the same DNAs, so splicing them together still lands on the expected result.
    assertSkinWeights(output.get(), expected.get(), threshold);
}

TEST_P(TestGeneSplicer, WiderPoolJointGroupInputsRefusedAgainstBaseArchetype) {
    auto wideArchetype = makeScoped<WideInputsPoolReader>(static_cast<std::uint16_t>(FixtureReader::archetype));
    auto wideDNA = makeScoped<WideInputsPoolReader>(static_cast<std::uint16_t>(0u));
    const Reader* wideDNAs[] = {wideDNA.get()};
    auto widePool = GenePool{wideArchetype.get(), wideDNAs, 1u, GenePoolMask::JointBehavior, &memRes};
    // The pool itself is well formed - its archetype and its DNA agree on every group - so it must be accepted here.
    // Only splicing it onto a narrower base archetype is unsafe.
    ASSERT_TRUE(Status::isOk());

    SpliceData sd{&memRes};
    sd.setBaseArchetype(archetype.get());
    ASSERT_TRUE(Status::isOk());

    sd.registerGenePool("wide", regionAffiliations.get(), &widePool);
    ASSERT_EQ(Status::get(), SpliceData::IncompatibleGenePool);
    ASSERT_EQ(sd.getPoolParams("wide"), nullptr);

    // With the pairing refused there is nothing left to splice through, so this must be a clean no-op.
    geneSplicer.spliceJointBehavior(&sd, output.get());
}

TEST_P(TestGeneSplicer, BaseArchetypeWithMoreJointsThanPoolRefused) {
    auto extraJointArchetype = makeScoped<ExtraJointReader>(static_cast<std::uint16_t>(FixtureReader::archetype));

    SpliceData sd{&memRes};
    auto poolName = std::to_string(static_cast<std::uint32_t>(GenePoolMask::JointBehavior));
    sd.registerGenePool(poolName.c_str(), regionAffiliations.get(), genePools[4].get());
    ASSERT_NE(sd.getPoolParams(poolName.c_str()), nullptr);

    // A status of IncompatibleGenePool rather than InvalidBaseArchetype is the point: this archetype passes the
    // per-reader screen, and only its pairing with a pool that knows fewer joints is refused.
    sd.setBaseArchetype(extraJointArchetype.get());
    ASSERT_EQ(Status::get(), SpliceData::IncompatibleGenePool);
    ASSERT_EQ(sd.getPoolParams(poolName.c_str()), nullptr);

    // With the pairing refused there is nothing left to splice through, so this must be a clean no-op.
    geneSplicer.spliceJointBehavior(&sd, output.get());
}

TEST_P(TestGeneSplicer, MissingDestinationOutputRefusedAfterRebase) {
    // Removing ownership leaves some active pool outputs without a destination. Refuse both fresh and rebased pairs.
    auto narrowArchetype = makeScoped<SingleOwnerJointGroupReader>(static_cast<std::uint16_t>(FixtureReader::archetype));
    auto poolName = std::to_string(static_cast<std::uint32_t>(GenePoolMask::JointBehavior));

    auto spliceOnto = [this, &poolName](const Reader* first, const Reader* second, GeneSplicerDNAReader* out) {
        SpliceData sd{&memRes};
        sd.setBaseArchetype(first);
        sd.registerGenePool(poolName.c_str(), regionAffiliations.get(), genePools[4].get());
        auto* poolParams = sd.getPoolParams(poolName.c_str());
        if (second != nullptr) {
            ASSERT_NE(poolParams, nullptr);
            poolParams->setSpliceWeights(0u,
                                         canonical::spliceWeights.data(),
                                         static_cast<std::uint32_t>(canonical::spliceWeights.size()));
            sd.setBaseArchetype(second);
        }
        ASSERT_EQ(Status::get(), SpliceData::IncompatibleGenePool);
        ASSERT_EQ(sd.getPoolParams(poolName.c_str()), nullptr);
        geneSplicer.spliceJointBehavior(&sd, out);
    };

    auto rebased = ScopedPtr<GeneSplicerDNAReader>(GeneSplicerDNAReader::create(narrowArchetype.get(), &memRes));
    auto fresh = ScopedPtr<GeneSplicerDNAReader>(GeneSplicerDNAReader::create(narrowArchetype.get(), &memRes));
    spliceOnto(archetype.get(), narrowArchetype.get(), rebased.get());
    spliceOnto(narrowArchetype.get(), nullptr, fresh.get());

    assertJointBehavior(rebased.get(), fresh.get(), threshold);
}

INSTANTIATE_TEST_SUITE_P(Integration,
                         TestGeneSplicer,
                         ::testing::Values(CalculationType::Scalar, CalculationType::SSE, CalculationType::AVX));

}  // namespace gs4
