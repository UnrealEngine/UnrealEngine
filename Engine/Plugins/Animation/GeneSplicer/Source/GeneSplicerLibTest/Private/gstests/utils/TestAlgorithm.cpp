// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "gstests/Defs.h"

#include "genesplicer/utils/Algorithm.h"

#ifdef _MSC_VER
    #pragma warning(push)
    #pragma warning(disable : 4365 4987)
#endif
#include <array>
#include <cstdint>
#include <iterator>
#include <limits>
#include <memory>
#include <numeric>
#include <vector>
#ifdef _MSC_VER
    #pragma warning(pop)
#endif

namespace gs4 {

class TestAlgorithm : public ::testing::Test {

protected:
    pma::AlignedMemoryResource memRes;
};

TEST_F(TestAlgorithm, MergeIndices) {
    Vector<std::uint32_t> indicesA{1, 2, 3};
    Vector<std::uint32_t> indicesB{2, 3, 4};
    Vector<std::uint32_t> expectedIndices{1, 2, 3, 4};
    Vector<std::uint32_t> resultIndices{};
    resultIndices.resize(expectedIndices.size());
    auto onePastLastAdded = mergeIndices(ConstArrayView<std::uint32_t>{indicesA},
                                         ConstArrayView<std::uint32_t>{indicesB},
                                         4u,
                                         resultIndices.begin(),
                                         &memRes);
    ASSERT_EQ(onePastLastAdded, resultIndices.end());
    ASSERT_ELEMENTS_AND_SIZE_EQ(resultIndices, expectedIndices);
}

// The two index arrays come from independently validated sources (a gene pool and the base archetype DNA) with no
// cross-check between them, so an index can exceed this merge's bound. It must be dropped, not marked out of bounds.
TEST_F(TestAlgorithm, MergeIndicesDropsOutOfRangeIndices) {
    Vector<std::uint32_t> indicesA{1, 9};
    Vector<std::uint32_t> indicesB{2, 4000};
    Vector<std::uint32_t> expectedIndices{1, 2};
    Vector<std::uint32_t> resultIndices{};
    resultIndices.resize(indicesA.size() + indicesB.size());
    auto onePastLastAdded = mergeIndices(ConstArrayView<std::uint32_t>{indicesA},
                                         ConstArrayView<std::uint32_t>{indicesB},
                                         2u,  // buffer covers indices 0..2, so 9 and 4000 have no slot
                                         resultIndices.begin(),
                                         &memRes);
    const auto resultSize = static_cast<std::size_t>(std::distance(resultIndices.begin(), onePastLastAdded));
    ASSERT_EQ(resultSize, expectedIndices.size());
    for (std::size_t i = 0u; i < resultSize; i++) {
        ASSERT_EQ(resultIndices[i], expectedIndices[i]);
    }
}

// An inclusive maximum of 65535 is the entire uint16 index space, which joint output indices legitimately reach on
// large rigs. Sizing the mark buffer in the index type wrapped 65535 + 1 to zero and silently merged nothing.
TEST_F(TestAlgorithm, MergeIndicesCoversFullUint16IndexSpace) {
    Vector<std::uint16_t> indicesA{0u, 65535u};
    Vector<std::uint16_t> indicesB{7u};
    Vector<std::uint16_t> expectedIndices{0u, 7u, 65535u};
    Vector<std::uint16_t> resultIndices{};
    resultIndices.resize(3u);
    auto onePastLastAdded = mergeIndices(ConstArrayView<std::uint16_t>{indicesA},
                                         ConstArrayView<std::uint16_t>{indicesB},
                                         std::numeric_limits<std::uint16_t>::max(),
                                         resultIndices.begin(),
                                         &memRes);
    ASSERT_EQ(static_cast<std::size_t>(std::distance(resultIndices.begin(), onePastLastAdded)), expectedIndices.size());
    ASSERT_ELEMENTS_AND_SIZE_EQ(resultIndices, expectedIndices);
}

// The multi-pass overload records what it emitted in a caller-owned buffer. That buffer is sized by the caller for the
// same index space, but the merge must not trust that in release builds: a short buffer is grown, not indexed past.
TEST_F(TestAlgorithm, MergeIndicesGrowsShortMergedBuffer) {
    Vector<std::uint16_t> indices{1u, 9u};
    std::array<ConstArrayView<std::uint16_t>, 1u> multipleIndices{{ConstArrayView<std::uint16_t>{indices}}};
    DynArray<char> merged{2u, cFalse, &memRes};  // covers indices 0..1 only
    Vector<std::uint16_t> resultIndices{};
    resultIndices.resize(2u);
    auto onePastLastAdded = mergeIndices(ConstArrayView<ConstArrayView<std::uint16_t>>{multipleIndices.data(), 1u},
                                         static_cast<std::uint16_t>(9u),
                                         resultIndices.begin(),
                                         merged,
                                         &memRes);
    ASSERT_EQ(std::distance(resultIndices.begin(), onePastLastAdded), 2);
    ASSERT_GE(merged.size(), 10u);
    EXPECT_NE(merged[1u], cFalse);
    EXPECT_NE(merged[9u], cFalse);
}

}  // namespace gs4
