// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "gstests/Assertions.h"
#include "gstests/Defs.h"
#include "gstests/Fixtures.h"
#include "gstests/splicedata/genepool/TestPool.h"

#include "genesplicer/splicedata/GenePoolMask.h"
#include "genesplicer/splicedata/genepool/BlendShapePool.h"
#include "genesplicer/splicedata/genepool/stream/FilteredInputArchive.h"
#include "genesplicer/splicedata/genepool/stream/FilteredOutputArchive.h"

#include <algorithm>
#include <cstddef>
#include <vector>

#ifdef _MSC_VER
    #pragma warning(push)
    #pragma warning(disable : 6326)
#endif

namespace gs4 {

using TestBlendShapePool = TestPool;

TEST_F(TestBlendShapePool, VertexIndices) {
    auto blendShapePool = BlendShapePool{arch.get(), ConstArrayView<const dna::Reader*>{readers}, &memRes};
    const auto& indices = blendShapePool.getVertexIndices();
    const auto& expectedIndices = canonical::expectedBlendShapePoolVertexIndices;
    assertBlendShapePoolVertexIndices(indices, expectedIndices);
}

TEST_F(TestBlendShapePool, Deltas) {
    auto blendShapePool = BlendShapePool{arch.get(), ConstArrayView<const dna::Reader*>{readers}, &memRes};
    const auto deltas = blendShapePool.getBlendShapeTargetDeltas();
    ASSERT_EQ(canonical::expectedBlendShapePoolBucketOffsets.size(), deltas.bucketOffsets.rowCount());
    for (std::size_t mi = 0u; mi < deltas.bucketOffsets.rowCount(); mi++) {
        const auto& bucketOffset = deltas.bucketOffsets[mi];
        ASSERT_ELEMENTS_AND_SIZE_EQ(bucketOffset, canonical::expectedBlendShapePoolBucketOffsets[mi]);
    }
    ASSERT_ELEMENTS_AND_SIZE_EQ(deltas.bucketDNABlockOffsets, canonical::expectedBlendShapePoolBucketDNABlockOffsets);
    ASSERT_ELEMENTS_AND_SIZE_EQ(deltas.bucketVertexIndices, canonical::expectedBlendShapePoolBucketVertexIndices);
    ASSERT_ELEMENTS_AND_SIZE_EQ(deltas.dnaBlocks, canonical::expectedBlendShapePoolDNADeltas);
    ASSERT_ELEMENTS_AND_SIZE_EQ(deltas.archBlocks, canonical::expectedBlendShapePoolArchDeltas);
    ASSERT_ELEMENTS_AND_SIZE_EQ(deltas.dnaIndices, canonical::expectedBlendShapePoolDNAIndices);
}

TEST_F(TestBlendShapePool, StoresOffsetsAsUInt64) {
    // bucketOffsets values and bucketDNABlockOffsets are std::size_t in memory but each occupies 8 bytes in a dump on
    // every host, like every other index the blob stores; every length prefix is the archive's 8-byte SizeType. With
    // the block arrays empty the whole dump is known, so the layout is pinned end to end.
    BlendShapeDeltas<4u> deltas{&memRes};
    const std::size_t bucketOffsets[] = {0u, 4u};
    deltas.bucketOffsets.appendRow(ConstArrayView<std::size_t>{bucketOffsets, 2u});
    // push_back rather than initializer-list assignment: GCC 12/13 misreport the one-element list copy as an
    // out-of-bounds memmove under -O3 (-Warray-bounds), and warnings are errors in CI.
    deltas.bucketVertexIndices.push_back(7u);
    deltas.bucketDNABlockOffsets.push_back(0u);
    deltas.bucketDNABlockOffsets.push_back(5u);
    deltas.bucketDNABlockOffsets.push_back(9u);
    auto stream = pma::makeScoped<trio::MemoryStream>();
    FilteredOutputArchive output{stream.get(), GenePoolMask::All, &memRes};
    output(deltas);

    std::vector<char> expected;
    appendUInt64(expected, 2u);  // bucketOffsets row indices: {0, 2}
    appendUInt64(expected, 0u);
    appendUInt64(expected, 2u);
    appendUInt64(expected, 2u);  // bucketOffsets values: {0, 4}
    appendUInt64(expected, 0u);
    appendUInt64(expected, 4u);
    appendUInt64(expected, 1u);  // bucketVertexIndices: {7} as uint32_t
    const char vertexIndex[] = {0, 0, 0, 7};
    expected.insert(expected.end(), vertexIndex, vertexIndex + sizeof(vertexIndex));
    appendUInt64(expected, 3u);  // bucketDNABlockOffsets: {0, 5, 9}
    appendUInt64(expected, 0u);
    appendUInt64(expected, 5u);
    appendUInt64(expected, 9u);
    appendUInt64(expected, 0u);  // archBlocks, dnaIndices, dnaBlocks: empty
    appendUInt64(expected, 0u);
    appendUInt64(expected, 0u);
    ASSERT_EQ(streamContents(stream.get()), expected);

    stream->seek(0u);
    FilteredInputArchive input{stream.get(), GenePoolMask::All, &memRes};
    BlendShapeDeltas<4u> loaded{&memRes};
    input(loaded);
    ASSERT_TRUE(input.isOk());
    ASSERT_ELEMENTS_AND_SIZE_EQ(loaded.bucketOffsets[0], deltas.bucketOffsets[0]);
    ASSERT_ELEMENTS_AND_SIZE_EQ(loaded.bucketVertexIndices, deltas.bucketVertexIndices);
    ASSERT_ELEMENTS_AND_SIZE_EQ(loaded.bucketDNABlockOffsets, deltas.bucketDNABlockOffsets);
}

}  // namespace gs4

#ifdef _MSC_VER
    #pragma warning(pop)
#endif
