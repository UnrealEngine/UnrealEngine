// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "genesplicer/splicedata/rawgenes/BlendShapeRawGenes.h"

#include "genesplicer/TypeDefs.h"
#include "genesplicer/splicedata/DNADataValidation.h"
#include "genesplicer/types/Aliases.h"
#include "genesplicer/types/VariableWidthMatrix.h"
#include "genesplicer/types/Vec3.h"
#include "genesplicer/utils/Algorithm.h"

#include <cstddef>
#include <cstdint>
#include <iterator>

namespace gs4 {

BlendShapeRawGenes::BlendShapeRawGenes(MemoryResource* memRes_) :
    memRes(memRes_),
    blendShapeTargets{memRes_} {
}

void BlendShapeRawGenes::set(const Reader* dna) {
    blendShapeTargets.clear();
    std::uint16_t meshCount = dna->getMeshCount();
    for (std::uint16_t meshIdx = 0u; meshIdx < meshCount; meshIdx++) {
        const std::uint32_t vertexCount = dna->getVertexPositionCount(meshIdx);
        const std::uint16_t bsCount = dna->getBlendShapeTargetCount(meshIdx);
        blendShapeTargets.appendRow(bsCount, RawBlendShapeTarget{memRes});

        for (std::uint16_t bsIdx = 0; bsIdx < bsCount; bsIdx++) {
            auto& blendShapeTarget = blendShapeTargets[meshIdx][bsIdx];
            blendShapeTarget.deltas.resize(vertexCount);

            auto dnaIndices = dna->getBlendShapeTargetVertexIndices(meshIdx, bsIdx);
            ConstVec3VectorView dnaDenseView{dna->getBlendShapeTargetDeltaXs(meshIdx, bsIdx),
                                             dna->getBlendShapeTargetDeltaYs(meshIdx, bsIdx),
                                             dna->getBlendShapeTargetDeltaZs(meshIdx, bsIdx)};
            for (std::size_t i = 0u; i < dnaIndices.size(); i++) {
                std::uint32_t idx = dnaIndices[i];
                blendShapeTarget.deltas.xs[idx] = dnaDenseView.Xs[i];
                blendShapeTarget.deltas.ys[idx] = dnaDenseView.Ys[i];
                blendShapeTarget.deltas.zs[idx] = dnaDenseView.Zs[i];
            }
            // The splice compacts the dense deltas in place by these indices, which takes them ascending and unique; a
            // reader only bounds them.
            if (vertexCount != 0u) {
                auto& vertexIndices = blendShapeTarget.vertexIndices;
                vertexIndices.resize(dnaIndices.size());
                auto onePastLastAdded = mergeIndices(ConstArrayView<ConstArrayView<std::uint32_t>>{&dnaIndices, 1u},
                                                     vertexCount - 1u,
                                                     vertexIndices.begin(),
                                                     memRes);
                vertexIndices.resize(static_cast<std::size_t>(std::distance(vertexIndices.begin(), onePastLastAdded)));
            }
            blendShapeTarget.blendShapeChannelIndex = dna->getBlendShapeChannelIndex(meshIdx, bsIdx);
        }
    }
}

void BlendShapeRawGenes::accustomize(const GenePoolInterface* genePool) {
    if (blendShapeTargets.size() == 0u) {
        return;
    }
    const auto blendShapeIndicesOther = genePool->getBlendShapeTargetVertexIndices();
    // The gene pool and the base archetype DNA are sized independently, so walk only the meshes both cover, and of
    // those only the ones the blend shape splice takes the pool into: a pool it leaves out adds no vertex index.
    std::size_t meshCount = blendShapeIndicesOther.size();
    if (blendShapeTargets.rowCount() < meshCount) {
        meshCount = blendShapeTargets.rowCount();
    }
    for (std::uint16_t meshIdx = 0u; meshIdx < meshCount; meshIdx++) {
        if (!blendShapeTargetsCompatible(blendShapeTargets[meshIdx], genePool, meshIdx)) {
            continue;
        }

        for (std::uint16_t bsIdx = 0u; bsIdx < blendShapeTargets[meshIdx].size(); bsIdx++) {
            auto& blendShapeTarget = blendShapeTargets[meshIdx][bsIdx];
            auto& vertexIndices = blendShapeTarget.vertexIndices;
            auto otherVertexIndices = blendShapeIndicesOther[meshIdx][bsIdx];

            // A mesh without vertices has nothing to merge into: mergeIndices would take maximumIndex = 0xFFFFFFFF.
            if (blendShapeTarget.deltas.size() == 0u) {
                continue;
            }

            DynArray<std::uint32_t> resultingIndices{memRes};
            resultingIndices.resize(vertexIndices.size() + otherVertexIndices.size());
            auto onePastLastAdded = mergeIndices(otherVertexIndices,
                                                 ConstArrayView<std::uint32_t>{vertexIndices},
                                                 static_cast<std::uint32_t>(blendShapeTarget.deltas.size() - 1u),
                                                 resultingIndices.begin(),
                                                 memRes);
            auto resultingSize = static_cast<std::size_t>(std::distance(resultingIndices.begin(), onePastLastAdded));

            resultingIndices.resize(resultingSize);
            vertexIndices = std::move(resultingIndices);
        }
    }
}

const VariableWidthMatrix<RawBlendShapeTarget>& BlendShapeRawGenes::getBlendShapeTargets() const {
    return blendShapeTargets;
}

}  // namespace gs4
