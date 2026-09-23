// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "riglogic/TypeDefs.h"
#include "riglogic/riglogic/RigMetadata.h"

#include <cstddef>
#include <cstdint>

namespace rl4 {

// Run by BOTH entry points: Joints::load() deserializes all four members raw, and JointsFactory::create()'s
// EulerAngles branch copies the DNA's variable attribute indices verbatim. getJointIndicesForLOD(lod) and
// getVariableAttributeIndices(lod) are reachable from the public API with an unclamped lod, so both matrices
// must cover the rig's LOD count; attribute-index values also subscript a jointAttributeCount-sized buffer.
// jointIndices values are identifiers handed back to the caller, never dereferenced internally, so they have
// no metadata bound (RigMetadata has no jointCount). loadJoints is the caller's Configuration flag - it decides
// whether the Null-shell shape (empty neutralValues) is legitimate, and lives outside RigMetadata.
struct JointsValidator {
    static bool validate(const Vector<float>& neutralValues,
                         const Matrix<std::uint16_t>& variableAttributeIndices,
                         const Matrix<std::uint16_t>& jointIndices,
                         const RigMetadata& metadata,
                         bool loadJoints) {
        const std::size_t lodCount = static_cast<std::size_t>(metadata.lodCount);
        const std::size_t jointAttributeCount = static_cast<std::size_t>(metadata.jointAttributeCount);

        // Both matrices are subscripted by lod for any lod < lodCount. A floor is required, not just a ceiling:
        // lodCount is deserialized as a bare scalar independent of these matrices, and RigInstance clamps the runtime
        // lod against lodCount only, so a short matrix would leave [lod] out of bounds for the higher LODs.
        if ((variableAttributeIndices.size() != lodCount) || (jointIndices.size() != lodCount)) {
            return false;
        }

        // A floor, not equality: jointAttributeCount is a uint16 narrowing while neutralValues is sized from the
        // un-narrowed product, and nothing derives a loop bound from this size. Gated on loadJoints because the
        // Null shell the factory's early-out builds (loadJoints=false on a DNA that HAS joints) legitimately dumps
        // empty neutralValues while the metadata keeps the DNA's real jointAttributeCount - the floor would reject
        // this library's own dump. The zero-LOD Null shell needs no gate: the matrix equality above forces it empty.
        if (loadJoints && (jointAttributeCount != 0ul) && (lodCount != 0ul) && (neutralValues.size() < jointAttributeCount)) {
            return false;
        }

        // Attribute indices address the joint-attribute buffer.
        for (const auto& indicesForLOD : variableAttributeIndices) {
            for (const auto attributeIndex : indicesForLOD) {
                if (static_cast<std::size_t>(attributeIndex) >= jointAttributeCount) {
                    return false;
                }
            }
        }

        return true;
    }
};

}  // namespace rl4
