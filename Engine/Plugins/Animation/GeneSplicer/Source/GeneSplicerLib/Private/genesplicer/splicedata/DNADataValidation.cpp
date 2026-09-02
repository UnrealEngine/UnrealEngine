// Copyright Epic Games, Inc. All Rights Reserved.

#include "genesplicer/splicedata/DNADataValidation.h"

#include "genesplicer/types/Aliases.h"

#ifdef _MSC_VER
    #pragma warning(push)
    #pragma warning(disable : 4365 4987)
#endif
#include <cstddef>
#include <cstdint>
#ifdef _MSC_VER
    #pragma warning(pop)
#endif

namespace gs4 {

bool dnaReaderDataValid(const Reader* reader) {
    if (reader == nullptr) {
        return false;
    }

    const std::uint16_t jointCount = reader->getJointCount();

    // Every joint parent is dereferenced while transforming neutral joints to world space, so it must be a valid joint.
    for (std::uint16_t jntIdx = 0u; jntIdx < jointCount; jntIdx++) {
        if (reader->getJointParentIndex(jntIdx) >= jointCount) {
            return false;
        }
    }

    const std::uint16_t meshCount = reader->getMeshCount();
    for (std::uint16_t meshIdx = 0u; meshIdx < meshCount; meshIdx++) {
        const std::uint32_t vertexCount = reader->getVertexPositionCount(meshIdx);
        const std::uint16_t blendShapeCount = reader->getBlendShapeTargetCount(meshIdx);

        // Position Y/Z arrays are stored separately from the X array that getVertexPositionCount reports; neutral mesh
        // construction reads all three axes up to that count, so a shorter axis is read past its end.
        if ((reader->getVertexPositionYs(meshIdx).size() < vertexCount) ||
            (reader->getVertexPositionZs(meshIdx).size() < vertexCount)) {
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

        const std::uint32_t skinWeightsCount = reader->getSkinWeightsCount(meshIdx);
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

    // Neutral joint translation/rotation X/Y/Z are six independently stored arrays, all indexed up to the joint count.
    if ((reader->getNeutralJointTranslationXs().size() < jointCount) ||
        (reader->getNeutralJointTranslationYs().size() < jointCount) ||
        (reader->getNeutralJointTranslationZs().size() < jointCount) ||
        (reader->getNeutralJointRotationXs().size() < jointCount) || (reader->getNeutralJointRotationYs().size() < jointCount) ||
        (reader->getNeutralJointRotationZs().size() < jointCount)) {
        return false;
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
        const std::uint16_t outputIndexBound =
            jointGroupJointIndices.size() == 0u ? 0u : static_cast<std::uint16_t>((maxJointIndex + 1u) * 9u);
        for (const auto outputIndex : reader->getJointGroupOutputIndices(grpIdx)) {
            if (outputIndex >= outputIndexBound) {
                return false;
            }
        }
    }

    return true;
}

}  // namespace gs4
