// Copyright Epic Games, Inc. All Rights Reserved.

#include "genesplicer/geometrysplicer/NeutralMeshSplicer.h"

#include "genesplicer/GeneSplicerDNAReaderImpl.h"
#include "genesplicer/Macros.h"
#include "genesplicer/TypeDefs.h"
#include "genesplicer/splicedata/PoolSpliceParamsFilter.h"
#include "genesplicer/splicedata/PoolSpliceParamsImpl.h"
#include "genesplicer/splicedata/SpliceDataImpl.h"
#include "genesplicer/splicedata/genepool/GenePoolImpl.h"
#include "genesplicer/types/BlockStorage.h"
#include "genesplicer/types/Vec3.h"

#include <cstdint>

namespace gs4 {

template<CalculationType CT>
void NeutralMeshSplicer<CT>::splice(const SpliceDataInterface* spliceData, GeneSplicerDNAReader* master_) {
    auto master = static_cast<GeneSplicerDNAReaderImpl*>(master_);
    auto masterMemRes = master->getMemoryResource();

    const auto& baseArch = spliceData->getBaseArchetype();
    const auto& baseArchMeshes = baseArch.getNeutralMeshes();

    auto neutralMeshPredicate = [](const RawGenes& baseArchetype, const PoolSpliceParamsImpl* pool, std::uint16_t meshIndex) {
            return baseArchetype.getNeutralMeshes()[meshIndex].size() == pool->getGenePool()->getVertexPositionCount(meshIndex);
        };
    auto poolsToSplicePerMesh = filterPoolSpliceParamsPerMesh(spliceData, neutralMeshPredicate, masterMemRes);

    for (std::uint16_t meshIdx = 0u; meshIdx <  poolsToSplicePerMesh.rowCount(); meshIdx++) {

        const auto& baseArchMesh = baseArchMeshes[meshIdx];
        RawVector3Vector resultingVertices = constructWithPadding(baseArchMesh, masterMemRes);

        for (auto poolParams : poolsToSplicePerMesh[meshIdx]) {
            auto genePool = poolParams->getGenePool();
            const auto& vertexWeights = poolParams->getVertexWeightsData();
            const auto& neutralMeshes = genePool->getNeutralMeshes();
            float scale = poolParams->getScale();

            BlockSplicer<CT>::splice(Matrix2DView<const XYZBlock<16u> >{neutralMeshes[meshIdx]},
                                     Matrix2DView<const VBlock<16u> > {vertexWeights[meshIdx]},
                                     poolParams->getDNAIndices(),
                                     resultingVertices,
                                     scale);
        }
        resultingVertices.resize(master->getVertexPositionCount(meshIdx));
        master->setVertexPositions(meshIdx, std::move(resultingVertices));
    }
}

template class NeutralMeshSplicer<CalculationType::Scalar>;
template class NeutralMeshSplicer<CalculationType::SSE>;
template class NeutralMeshSplicer<CalculationType::AVX>;

}  // namespace gs4
