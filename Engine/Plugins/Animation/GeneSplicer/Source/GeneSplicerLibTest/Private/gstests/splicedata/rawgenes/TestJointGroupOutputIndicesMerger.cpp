// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "gstests/Assertions.h"
#include "gstests/Defs.h"
#include "gstests/FixtureReader.h"

#include "genesplicer/splicedata/rawgenes/JointGroupOutputIndicesMerger.h"

#include <array>
#include <cstdint>
#include <iterator>
#include <numeric>

namespace gs4 {

class TestJointGroupOutputIndicesMerger : public ::testing::Test {
protected:
    using ReaderVector = Vector<const dna::Reader*>;

protected:
    void SetUp() override {
        arch = makeScoped<FixtureReader>(static_cast<std::uint16_t>(FixtureReader::archetype));
        dna0 = makeScoped<FixtureReader>(static_cast<std::uint16_t>(0u));
        dna1 = makeScoped<FixtureReader>(static_cast<std::uint16_t>(1u));
        expectedDNA = makeScoped<FixtureReader>(static_cast<std::uint16_t>(FixtureReader::expected));
    }

protected:
    AlignedMemoryResource memRes;
    ScopedPtr<FixtureReader> expectedDNA;
    ScopedPtr<FixtureReader> arch;
    ScopedPtr<FixtureReader> dna0;
    ScopedPtr<FixtureReader> dna1;
};

TEST_F(TestJointGroupOutputIndicesMerger, merge) {
    std::uint16_t jointGroupIndex = 0u;
    auto jointIndices = arch->getJointGroupJointIndices(jointGroupIndex);
    JointGroupOutputIndicesMerger merger{jointIndices, &memRes};
    merger.add(dna0->getJointGroupOutputIndices(jointGroupIndex), dna0->getJointGroupLODs(jointGroupIndex));
    merger.add(dna1->getJointGroupOutputIndices(jointGroupIndex), dna1->getJointGroupLODs(jointGroupIndex));
    merger.add(arch->getJointGroupOutputIndices(jointGroupIndex), arch->getJointGroupLODs(jointGroupIndex));

    Vector<std::uint16_t> actualOutputIndices{&memRes};
    actualOutputIndices.resize(arch->getJointCount() * 9u);

    Vector<std::uint16_t> actualLODs{&memRes};
    actualLODs.resize(arch->getJointGroupLODs(jointGroupIndex).size());

    auto end = merger.merge(actualOutputIndices.begin(), actualLODs.end());
    actualOutputIndices.resize(static_cast<std::size_t>(std::distance(actualOutputIndices.begin(), end)));

    auto expectedOutputIndices = expectedDNA->getJointGroupOutputIndices(jointGroupIndex);
    auto expectedLODs = expectedDNA->getJointGroupLODs(jointGroupIndex);

    ASSERT_ELEMENTS_AND_SIZE_EQ(expectedOutputIndices, actualOutputIndices);
    ASSERT_ELEMENTS_AND_SIZE_EQ(expectedLODs, actualLODs);
}

// Readers may assign the same output index to different LODs. The merge walks the LODs one at a time and used to
// emit each LOD's union independently, so an index present at LOD 1 in one reader and at LOD 0 in another came out
// twice - and a destination sized for the union (one slot per joint attribute) overflowed by the duplicates.
TEST_F(TestJointGroupOutputIndicesMerger, OutputAtDifferentLODsAcrossReadersEmittedOnce) {
    const std::array<std::uint16_t, 1u> jointIndices{{0u}};
    std::array<std::uint16_t, 9u> outputs{};
    std::iota(outputs.begin(), outputs.end(), static_cast<std::uint16_t>(0u));
    const std::array<std::uint16_t, 2u> allAtHighestDetail{{9u, 0u}};
    const std::array<std::uint16_t, 2u> allAtLowestDetail{{9u, 9u}};

    JointGroupOutputIndicesMerger merger{{jointIndices.data(), jointIndices.size()}, &memRes};
    merger.add({outputs.data(), outputs.size()}, {allAtHighestDetail.data(), allAtHighestDetail.size()});
    merger.add({outputs.data(), outputs.size()}, {allAtLowestDetail.data(), allAtLowestDetail.size()});

    // Exactly the union: one joint, nine attribute positions.
    Vector<std::uint16_t> merged{9u, {}, &memRes};
    Vector<std::uint16_t> lods{2u, {}, &memRes};
    auto end = merger.merge(merged.begin(), lods.end());

    ASSERT_EQ(std::distance(merged.begin(), end), 9);
    ASSERT_ELEMENTS_EQ(merged, outputs, 9u);
    // An index keeps the lowest-detail LOD any reader gives it, so everything is already present at LOD 1.
    EXPECT_EQ(lods[0], 9u);
    EXPECT_EQ(lods[1], 9u);
}

}  // namespace gs4
