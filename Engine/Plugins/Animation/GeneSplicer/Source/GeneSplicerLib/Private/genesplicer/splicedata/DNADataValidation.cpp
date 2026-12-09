// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "genesplicer/splicedata/DNADataValidation.h"

#include "genesplicer/TypeDefs.h"
#include "genesplicer/splicedata/genepool/GenePoolInterface.h"
#include "genesplicer/splicedata/genepool/SingleJointBehavior.h"
#include "genesplicer/splicedata/rawgenes/RawGenes.h"
#include "genesplicer/types/Aliases.h"
#include "genesplicer/types/BlockStorage.h"

#ifdef _MSC_VER
    #pragma warning(push)
    #pragma warning(disable : 4365 4987)
#endif
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#ifdef _MSC_VER
    #pragma warning(pop)
#endif

namespace gs4 {

bool dnaReaderDataValid(const Reader* reader) {
    if (reader == nullptr) {
        return false;
    }

    const std::uint16_t jointCount = reader->getJointCount();

    const std::uint16_t meshCount = reader->getMeshCount();
    for (std::uint16_t meshIdx = 0u; meshIdx < meshCount; meshIdx++) {
        const std::uint32_t vertexCount = reader->getVertexPositionCount(meshIdx);
        const std::uint16_t blendShapeCount = reader->getBlendShapeTargetCount(meshIdx);

        // The three position views are stored separately and are each the count long: the count sizes the blend shape
        // and skin weight buffers, the views the neutral mesh, and neutral mesh construction reads every axis up to the
        // count.
        if ((reader->getVertexPositionXs(meshIdx).size() != vertexCount) ||
            (reader->getVertexPositionYs(meshIdx).size() != vertexCount) ||
            (reader->getVertexPositionZs(meshIdx).size() != vertexCount)) {
            return false;
        }

        for (std::uint16_t bsIdx = 0u; bsIdx < blendShapeCount; bsIdx++) {
            const auto vertexIndices = reader->getBlendShapeTargetVertexIndices(meshIdx, bsIdx);
            const std::size_t indexCount = vertexIndices.size();
            // Delta X/Y/Z are stored separately from the vertex-index array that drives the copy; a shorter delta array
            // is read past its end.
            if ((reader->getBlendShapeTargetDeltaXs(meshIdx, bsIdx).size() < indexCount) ||
                (reader->getBlendShapeTargetDeltaYs(meshIdx, bsIdx).size() < indexCount) ||
                (reader->getBlendShapeTargetDeltaZs(meshIdx, bsIdx).size() < indexCount)) {
                return false;
            }
            // Each vertex index is used as the write offset into a per-vertex-count delta buffer, so it must be in range.
            for (const auto vertexIndex : vertexIndices) {
                if (vertexIndex >= vertexCount) {
                    return false;
                }
            }
        }

        // Skin weights are per vertex: the splicer walks one skin row per vertex-weight row, and the vertex weights are
        // sized from the vertex count (through the region affiliations), so more skin rows than vertices runs past them.
        const std::uint32_t skinWeightsCount = reader->getSkinWeightsCount(meshIdx);
        if (skinWeightsCount > vertexCount) {
            return false;
        }
        for (std::uint32_t vtxIdx = 0u; vtxIdx < skinWeightsCount; vtxIdx++) {
            const auto jointIndices = reader->getSkinWeightsJointIndices(meshIdx, vtxIdx);
            const auto values = reader->getSkinWeightsValues(meshIdx, vtxIdx);
            // Joint indices and weights are zipped together, and each joint index maps into a jointCount-wide structure.
            if (jointIndices.size() != values.size()) {
                return false;
            }
            for (const auto jointIndex : jointIndices) {
                if (jointIndex >= jointCount) {
                    return false;
                }
            }
        }
    }

    // RawGenes reports the translation count as its uint16 joint count, so it must fit.
    const std::size_t translationXCount = reader->getNeutralJointTranslationXs().size();
    if ((translationXCount < jointCount) || (translationXCount > std::numeric_limits<std::uint16_t>::max())) {
        return false;
    }

    // RawVector3Vector requires matching lanes; world-space conversion walks the translation span for both attributes.
    const std::size_t rotationXCount = reader->getNeutralJointRotationXs().size();
    if ((reader->getNeutralJointTranslationYs().size() != translationXCount) ||
        (reader->getNeutralJointTranslationZs().size() != translationXCount) ||
        (reader->getNeutralJointRotationYs().size() != rotationXCount) ||
        (reader->getNeutralJointRotationZs().size() != rotationXCount)) {
        return false;
    }

    if (rotationXCount < translationXCount) {
        return false;
    }

    // Parent transforms must already exist, including any neutral joints beyond the declared name count.
    for (std::uint16_t jntIdx = 0u; jntIdx < translationXCount; jntIdx++) {
        if (reader->getJointParentIndex(jntIdx) > jntIdx) {
            return false;
        }
    }

    // Joint group output indices are marked into a buffer sized (max(jointGroupJointIndices) + 1) * 9 by mergeIndices,
    // and each output index also selects jointValues[outputIndex / 9]. Validate both against the same bound.
    const std::uint16_t jointGroupCount = reader->getJointGroupCount();
    for (std::uint16_t grpIdx = 0u; grpIdx < jointGroupCount; grpIdx++) {
        const auto jointGroupJointIndices = reader->getJointGroupJointIndices(grpIdx);
        std::uint16_t maxJointIndex = 0u;
        for (const auto jointIndex : jointGroupJointIndices) {
            if (jointIndex >= jointCount) {
                return false;
            }
            if (jointIndex > maxJointIndex) {
                maxJointIndex = jointIndex;
            }
        }
        // Kept at 32 bits: above joint 7280 the bound passes 65535, and narrowing it would wrap and refuse valid indices.
        const std::uint32_t outputIndexBound =
            jointGroupJointIndices.size() == 0u ? 0u : (static_cast<std::uint32_t>(maxJointIndex) + 1u) * 9u;
        const auto outputIndices = reader->getJointGroupOutputIndices(grpIdx);
        for (const auto outputIndex : outputIndices) {
            if (outputIndex >= outputIndexBound) {
                return false;
            }
        }

        // A group naming outputs but no inputs is inert, well-formed DNA: the pool leaves its positions unnamed
        // (SingleJointBehavior::setValues) and the splice pairing refuses a pool that would target it as a base group
        // (baseArchetypeCompatible), so it is accepted here. The width itself is narrowed to uint16 when the pool's
        // accumulators are sized (JointBehaviorPool), while the value rows are copied at full width - a count that does
        // not fit is unauthorable (the writer takes a uint16 count) and would overflow those accumulators.
        const std::size_t inputIndexCount = reader->getJointGroupInputIndices(grpIdx).size();
        if (inputIndexCount > std::numeric_limits<std::uint16_t>::max()) {
            return false;
        }

        // Each named output selects a full inputCount-wide row from the independent value array.
        if (reader->getJointGroupValues(grpIdx).size() < (outputIndices.size() * inputIndexCount)) {
            return false;
        }

        // Merging reads LOD 0 and subtracts adjacent bounds to slice the output rows.
        const auto jointGroupLODs = reader->getJointGroupLODs(grpIdx);
        if ((jointGroupLODs.size() == 0u) || (jointGroupLODs.size() < reader->getLODCount())) {
            return false;
        }
        std::size_t previousLOD = outputIndices.size();
        for (const auto lod : jointGroupLODs) {
            if (lod > previousLOD) {
                return false;
            }
            previousLOD = lod;
        }
    }

    return true;
}

bool baseArchetypeCompatible(const RawGenes& baseArchetype, const GenePoolInterface* genePool, MemoryResource* memRes) {
    if (genePool == nullptr) {
        return false;
    }
    const auto baseJointGroups = baseArchetype.getJointGroups();
    const std::uint16_t poolJointGroupCount = genePool->getJointGroupCount();
    // Mirrors JointBehaviorSplicer::splice's pool gate.
    if ((poolJointGroupCount == 0u) || (poolJointGroupCount != baseJointGroups.size())) {
        return true;
    }

    // The base supplies the loop bound; the pool supplies per-joint offsets, values and weights.
    const std::uint16_t baseJointCount = baseArchetype.getJointCount();
    if (baseJointCount > genePool->getJointCount()) {
        return false;
    }
    const auto jointValues = genePool->getJointBehaviorValues();
    if (jointValues.size() < baseJointCount) {
        return false;
    }

    // Deliberately parallel to the mapping the splicer builds: a joint no group names keeps group 0.
    Vector<std::uint16_t> jointToGroupMapping{baseJointCount, {}, memRes};
    for (std::uint16_t grpIdx = 0u; grpIdx < baseJointGroups.size(); grpIdx++) {
        for (const auto jointIndex : baseJointGroups[grpIdx].jointIndices) {
            if (jointIndex >= baseJointCount) {
                return false;
            }
            jointToGroupMapping[jointIndex] = grpIdx;
        }
    }

    for (std::uint16_t jntIdx = 0u; jntIdx < baseJointCount; jntIdx++) {
        const auto& baseJointGroup = baseJointGroups[jointToGroupMapping[jntIdx]];
        const std::size_t inputCount = baseJointGroup.inputIndices.size();
        const std::size_t blockBound = getBlockCount(inputCount);
        const auto& valueBlocks = jointValues[jntIdx].getValues();
        for (const auto outputOffset : jointValues[jntIdx].getOutputOffsets()) {
            if (outputOffset >= valueBlocks.size()) {
                return false;
            }
            // Whole blocks come from the pool; only the trailing remainder comes from the base input span.
            if (valueBlocks[outputOffset].rowCount() > blockBound) {
                return false;
            }
            // The destination row is this output index's position in the receiving group - the lookup
            // OutputIndexTargetOffsets records - and the kernel writes one inputCount-wide row there. An index the
            // group does not name would be spliced into row 0 of a group it does not belong to, so it is refused too.
            const std::uint32_t outputIndex = static_cast<std::uint32_t>(jntIdx) * 9u + outputOffset;
            const auto& targetOutputIndices = baseJointGroup.outputIndices;
            const auto rowIt = std::find(targetOutputIndices.begin(), targetOutputIndices.end(), outputIndex);
            if (rowIt == targetOutputIndices.end()) {
                return false;
            }
            const auto row = static_cast<std::size_t>(std::distance(targetOutputIndices.begin(), rowIt));
            if ((row + 1u) * inputCount > baseJointGroup.values.size()) {
                return false;
            }
        }
    }
    return true;
}

bool blendShapeTargetsCompatible(ConstArrayView<RawBlendShapeTarget> baseTargets,
                                 const GenePoolInterface* genePool,
                                 std::uint16_t meshIndex) {
    if (genePool->getBlendShapeTargetCount(meshIndex) != baseTargets.size()) {
        return false;
    }
    const std::size_t vertexCount = genePool->getVertexCount(meshIndex);
    return std::all_of(baseTargets.begin(), baseTargets.end(), [vertexCount](const RawBlendShapeTarget& target) {
        return target.deltas.size() == vertexCount;
    });
}

bool skinWeightLayoutsCompatible(const GenePoolInterface* lhs, const GenePoolInterface* rhs) {
    // The skin weight splice takes the joint identities and influence width of every vertex from the FIRST admitted
    // pool and reads every other pool's weight block with them (SkinWeightMeshSplicer). Two pools are admitted to the
    // same mesh exactly when their skin row counts match the base archetype's, so pools that agree on a mesh's row
    // count must also agree on every row's joint indices; pools that differ in row count never meet and may differ.
    const auto lhsMeshes = lhs->getSkinWeightJointIndices();
    const auto rhsMeshes = rhs->getSkinWeightJointIndices();
    const std::size_t meshCount = (lhsMeshes.size() < rhsMeshes.size()) ? lhsMeshes.size() : rhsMeshes.size();
    for (std::size_t meshIdx = 0u; meshIdx < meshCount; meshIdx++) {
        const auto& lhsRows = lhsMeshes[meshIdx];
        const auto& rhsRows = rhsMeshes[meshIdx];
        if (lhsRows.rowCount() != rhsRows.rowCount()) {
            continue;
        }
        for (std::size_t vtxIdx = 0u; vtxIdx < lhsRows.rowCount(); vtxIdx++) {
            const auto lhsRow = lhsRows[vtxIdx];
            const auto rhsRow = rhsRows[vtxIdx];
            if (lhsRow.size() != rhsRow.size()) {
                return false;
            }
            for (std::size_t i = 0u; i < lhsRow.size(); i++) {
                if (lhsRow[i] != rhsRow[i]) {
                    return false;
                }
            }
        }
        // A loaded pool's block dimensions are fields of their own, so equal joint layouts do not imply equal block
        // widths there - and the splice sizes its accumulators from the first pool's block and reads every pool's
        // block at that width. Both pools hold the section here, so isValid() has already pinned one block row per
        // mesh in each.
        const auto lhsBlocks = lhs->getSkinWeightValues()[meshIdx];
        const auto rhsBlocks = rhs->getSkinWeightValues()[meshIdx];
        if (lhsBlocks.size() != rhsBlocks.size()) {
            return false;
        }
        for (std::size_t blockIdx = 0u; blockIdx < lhsBlocks.size(); blockIdx++) {
            if (lhsBlocks[blockIdx].columnCount() != rhsBlocks[blockIdx].columnCount()) {
                return false;
            }
        }
    }
    return true;
}

}  // namespace gs4
