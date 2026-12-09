// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "gstests/FixtureReader.h"
#include "gstests/splicedata/MockedRegionAffiliationReader.h"

#include "genesplicer/splicedata/DNADataValidation.h"
#include "genesplicer/splicedata/PoolSpliceParamsImpl.h"
#include "genesplicer/splicedata/rawgenes/RawGenes.h"
#include "genesplicer/types/PImplExtractor.h"

#include <gtest/gtest.h>

#include <cstdint>
#include <numeric>

namespace gs4 {

namespace {

class RepeatedJointReader : public FixtureReader {
public:
    explicit RepeatedJointReader(bool missingOutput = false) :
        FixtureReader{static_cast<std::uint16_t>(FixtureReader::archetype)},
        joints{0u, 2u},
        outputs{7u, 1u, 3u, 19u, 20u, 21u, 22u, 23u},
        values(16u, 0.0f),
        lods{8u, 8u, 8u} {
        if (missingOutput) {
            outputs.erase(outputs.begin());
            for (auto& lod : lods) {
                --lod;
            }
        }
    }

    ConstArrayView<std::uint16_t> getJointGroupJointIndices(std::uint16_t group) const override {
        return group == 1u ? ConstArrayView<std::uint16_t>{joints} : FixtureReader::getJointGroupJointIndices(group);
    }

    ConstArrayView<std::uint16_t> getJointGroupOutputIndices(std::uint16_t group) const override {
        return group == 1u ? ConstArrayView<std::uint16_t>{outputs} : FixtureReader::getJointGroupOutputIndices(group);
    }

    ConstArrayView<float> getJointGroupValues(std::uint16_t group) const override {
        return group == 1u ? ConstArrayView<float>{values} : FixtureReader::getJointGroupValues(group);
    }

    ConstArrayView<std::uint16_t> getJointGroupLODs(std::uint16_t group) const override {
        return group == 1u ? ConstArrayView<std::uint16_t>{lods} : FixtureReader::getJointGroupLODs(group);
    }

private:
    Vector<std::uint16_t> joints;
    Vector<std::uint16_t> outputs;
    Vector<float> values;
    Vector<std::uint16_t> lods;
};

}  // namespace

TEST(JointBehaviorTargetMapping, UsesSplicerDestinationGroupAndRebases) {
    AlignedMemoryResource memRes;
    FixtureReader archetype{static_cast<std::uint16_t>(FixtureReader::archetype)};
    FixtureReader dna{0u};
    const Reader* readers[] = {&dna};
    GenePool pool{&archetype, readers, 1u, GenePoolMask::All, &memRes};
    ASSERT_TRUE(Status::isOk());
    MockedRegionAffiliationReader raf;
    auto params = makeScoped<PoolSpliceParamsImpl>(&raf, &pool, &memRes);
    ASSERT_NE(params.get(), nullptr);
    RepeatedJointReader repeated;
    RawGenes raw{&memRes};
    raw.set(&repeated);
    ASSERT_TRUE(baseArchetypeCompatible(raw, PImplExtractor<GenePool>::get(&pool), &memRes));

    params->generateJointBehaviorOutputIndexTargetOffsets(raw);
    const auto& offsets = params->getJointBehaviorOutputIndexTargetOffsets();
    // The final owner has a different row ordering from the pool's group.
    EXPECT_EQ(offsets[0u][7u], 0u);
    EXPECT_EQ(offsets[0u][1u], 1u);
    EXPECT_EQ(offsets[0u][3u], 2u);

    raw.set(&archetype);
    params->generateJointBehaviorOutputIndexTargetOffsets(raw);
    EXPECT_EQ(offsets[0u][7u], 2u);
    EXPECT_EQ(offsets[0u][1u], 0u);
    EXPECT_EQ(offsets[0u][3u], 1u);
}

TEST(JointBehaviorTargetMapping, RefusesMissingOutputInSplicerDestinationGroup) {
    AlignedMemoryResource memRes;
    FixtureReader archetype{static_cast<std::uint16_t>(FixtureReader::archetype)};
    FixtureReader dna{0u};
    const Reader* readers[] = {&dna};
    GenePool pool{&archetype, readers, 1u, GenePoolMask::All, &memRes};
    ASSERT_TRUE(Status::isOk());
    RepeatedJointReader repeated{true};
    ASSERT_TRUE(dnaReaderDataValid(&repeated));
    RawGenes raw{&memRes};
    raw.set(&repeated);
    raw.accustomize(PImplExtractor<GenePool>::get(&pool));
    EXPECT_FALSE(baseArchetypeCompatible(raw, PImplExtractor<GenePool>::get(&pool), &memRes));
}

TEST(JointBehaviorTargetMapping, PreservesRowsBeyondByteRange) {
    AlignedMemoryResource memRes;
    OutputIndexTargetOffsets mapping{29u, &memRes};
    Vector<std::uint16_t> outputs(257u);
    std::iota(outputs.begin(), outputs.end(), static_cast<std::uint16_t>(0u));
    mapping.mapOutputIndex(28u, 4u, {outputs});  // output index 28 * 9 + 4 == 256
    EXPECT_EQ(mapping.get()[28u][4u], 256u);
}

}  // namespace gs4
