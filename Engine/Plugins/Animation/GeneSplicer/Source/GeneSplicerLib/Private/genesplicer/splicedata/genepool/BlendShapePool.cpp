// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "genesplicer/splicedata/genepool/BlendShapePool.h"

#include "genesplicer/CalculationType.h"
#include "genesplicer/TypeDefs.h"
#include "genesplicer/types/Block.h"
#include "genesplicer/types/BlockStorage.h"
#include "genesplicer/types/Matrix.h"
#include "genesplicer/types/PImplExtractor.h"
#include "genesplicer/types/Vec3.h"

#include <cstdint>

namespace gs4 {

BlendShapePool::BlendShapePool(MemoryResource* memRes_) :
    vertexIndices{memRes_},
    deltas{memRes_} {
}

BlendShapePool::BlendShapePool(const Reader* deltaArchetype, ConstArrayView<const Reader*> dnas, MemoryResource* memRes_) :
    vertexIndices{memRes_},
    deltas{BlendShapeDeltasFactory<4>()(deltaArchetype, dnas, memRes_)} {
    fillVertexIndices(deltaArchetype, dnas, memRes_);
}

void BlendShapePool::fillVertexIndices(const Reader* deltaArchetype, ConstArrayView<const Reader*> dnas, MemoryResource* memRes) {
    const std::uint16_t meshCount = deltaArchetype->getMeshCount();
    const auto dnaCount = static_cast<std::uint16_t>(dnas.size());
    vertexIndices.resize(meshCount, VariableWidthMatrix<std::uint32_t>{memRes});
    for (std::uint16_t meshIdx = 0u; meshIdx < meshCount; meshIdx++) {
        const std::uint32_t vertexCount = deltaArchetype->getVertexPositionCount(meshIdx);
        const std::uint16_t bsCount = deltaArchetype->getBlendShapeTargetCount(meshIdx);
        vertexIndices[meshIdx].reserve(bsCount, bsCount * vertexCount);
        for (std::uint16_t bsIdx = 0; bsIdx < bsCount; bsIdx++) {
            Vector<char> containsVertexIndex{vertexCount, cFalse, memRes};
            Vector<std::uint32_t> blendShapeVertexIndices{vertexCount, {}, memRes};
            for (std::size_t dnaIdx = 0; dnaIdx < dnaCount; dnaIdx++) {
                for (const auto vertexIndex : dnas[dnaIdx]->getBlendShapeTargetVertexIndices(meshIdx, bsIdx)) {
                    containsVertexIndex[vertexIndex] = cTrue;
                }
            }
            std::size_t vertexIndexCount = 0u;
            for (std::uint32_t i = 0; i < containsVertexIndex.size(); i++) {
                if (containsVertexIndex[i] == cTrue) {
                    blendShapeVertexIndices[vertexIndexCount] = i;
                    vertexIndexCount++;
                }
            }
            vertexIndices[meshIdx].appendRow(ConstArrayView<std::uint32_t>{blendShapeVertexIndices.data(), vertexIndexCount});
        }
        vertexIndices[meshIdx].shrinkToFit();
    }
}

const BlendShapeDeltas<4u>& BlendShapePool::getBlendShapeTargetDeltas() const {
    return deltas;
}

ConstArrayView<VariableWidthMatrix<std::uint32_t>> BlendShapePool::getVertexIndices() const {
    return {vertexIndices.data(), vertexIndices.size()};
}

std::uint16_t BlendShapePool::getBlendShapeCount(std::uint16_t meshIndex) const {
    if (meshIndex >= vertexIndices.size()) {
        return 0u;
    }
    return static_cast<std::uint16_t>(vertexIndices[meshIndex].rowCount());
}

bool BlendShapePool::isValid(ConstArrayView<std::uint32_t> vertexCountPerMesh, std::uint16_t dnaCount) const {
    // Each stored vertex index is a write offset into its mesh's delta buffer, so it must be within that mesh's count.
    for (std::size_t meshIdx = 0u; meshIdx < vertexIndices.size(); meshIdx++) {
        if (meshIdx >= vertexCountPerMesh.size()) {
            return false;
        }
        const std::uint32_t vertexCount = vertexCountPerMesh[meshIdx];
        const auto& meshVertexIndices = vertexIndices[meshIdx];
        // rowIndices and values deserialize as independent arrays: without this, rowCount() underflows to SIZE_MAX on
        // an empty rowIndices and columnCount() underflows on a non-monotonic one. Accustomizing walks these rows per
        // blend-shape target and sizes an allocation from the row width, so the layout must hold before either is read.
        if (!meshVertexIndices.hasValidRowRange()) {
            return false;
        }
        const std::uint32_t* values = meshVertexIndices.data();
        for (std::size_t i = 0u; i < meshVertexIndices.size(); i++) {
            if (values[i] >= vertexCount) {
                return false;
            }
        }
    }
    // The blend-shape splicer uses each bucket's vertex index as a direct write offset into the mesh's padded delta
    // buffer, so every bucket start (and the BlockSize-wide store it drives) must fit that mesh's padded vertex count,
    // and it loads and stores that block through aligned vector operations, so every bucket starts on a block boundary.
    // bucketOffsets partition the flat bucket arrays per mesh, so validate its row layout before trusting the offsets.
    const auto& bucketOffsets = deltas.bucketOffsets;
    const auto& bucketVertexIndices = deltas.bucketVertexIndices;
    if (!bucketOffsets.hasValidRowRange()) {
        return false;
    }
    // Each reported target needs [bsIdx, bsIdx + 1] in the independently stored bucket-offset row.
    // No-target meshes need no row; a factory producing empty deltas must still cover any reported targets.
    for (std::size_t meshIdx = 0u; meshIdx < vertexIndices.size(); meshIdx++) {
        const std::size_t targetCount = vertexIndices[meshIdx].rowCount();
        if (targetCount == 0u) {
            continue;
        }
        if ((meshIdx >= bucketOffsets.rowCount()) || (bucketOffsets[meshIdx].size() <= targetCount)) {
            return false;
        }
    }
    const std::uint64_t blockSize = deltas.getBlockSize();
    for (std::size_t meshIdx = 0u; meshIdx < bucketOffsets.rowCount(); meshIdx++) {
        const auto meshBucketOffsets = bucketOffsets[meshIdx];
        if (meshBucketOffsets.size() == 0u) {
            continue;
        }
        if (meshIdx >= vertexCountPerMesh.size()) {
            return false;
        }
        // Each bucketOffsets entry is a start position into the flat bucket arrays; confirm they climb and stay within
        // both parallel arrays the splicer reads (bucket vertex indices and the archetype blocks).
        std::size_t bucketOffset = meshBucketOffsets[0u];
        for (std::size_t col = 1u; col < meshBucketOffsets.size(); col++) {
            if (meshBucketOffsets[col] < bucketOffset) {
                return false;
            }
            bucketOffset = meshBucketOffsets[col];
        }
        const std::size_t bucketBegin = meshBucketOffsets[0u];
        const std::size_t bucketEnd = bucketOffset;
        if ((bucketEnd > bucketVertexIndices.size()) || (bucketEnd > deltas.archBlocks.size())) {
            return false;
        }
        const std::uint64_t vertexCount = vertexCountPerMesh[meshIdx];
        const std::uint64_t paddedVertexCount = ((vertexCount + blockSize - 1u) / blockSize) * blockSize;
        for (std::size_t bucket = bucketBegin; bucket < bucketEnd; bucket++) {
            const std::uint64_t bucketVertexIndex = bucketVertexIndices[bucket];
            if ((bucketVertexIndex % blockSize != 0u) || (bucketVertexIndex + blockSize > paddedVertexCount)) {
                return false;
            }
            // For the same bucket the splicer reads a [bucketDNABlockOffsets[bucket], bucketDNABlockOffsets[bucket + 1])
            // window into the parallel dnaIndices/dnaBlocks arrays, so those offsets must climb and stay in bounds.
            if ((bucket + 1u) >= deltas.bucketDNABlockOffsets.size()) {
                return false;
            }
            const std::size_t blocksBegin = deltas.bucketDNABlockOffsets[bucket];
            const std::size_t blocksEnd = deltas.bucketDNABlockOffsets[bucket + 1u];
            if ((blocksEnd < blocksBegin) || (blocksEnd > deltas.dnaIndices.size()) || (blocksEnd > deltas.dnaBlocks.size())) {
                return false;
            }
            // Entries select DNA rows in the independently sized vertex-weight matrix.
            for (std::size_t block = blocksBegin; block < blocksEnd; block++) {
                if (deltas.dnaIndices[block] >= dnaCount) {
                    return false;
                }
            }
        }
    }
    return true;
}

}  // namespace gs4
