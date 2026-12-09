// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "dna/stream/Validator.h"

#include "dna/DNA.h"
#include "dna/StreamReader.h"
#include "dna/stream/StreamStatusProvider.h"

#ifdef _MSC_VER
    #pragma warning(push)
    #pragma warning(disable : 4365 4987)
#endif
#include <cstddef>
#include <cstdint>
#include <limits>
#ifdef _MSC_VER
    #pragma warning(pop)
#endif

namespace dna {

bool Validator::validate(const DNA& dna) {
    // Every structural defect the reader detects is reported as InvalidDataError; the mesh/blend-shape-channel
    // mapping is a parallel-array mismatch like the joint-group checks below, not a distinct failure class.
    if (dna.definition.meshBlendShapeChannelMapping.sourceSize() != dna.definition.meshBlendShapeChannelMapping.targetSize()) {
        status.set(StreamReader::InvalidDataError);
        return false;
    }

    // The reader answers the length of each of these tables as a 16-bit count: a table longer than such a count states
    // would answer a wrapped one
    const std::size_t countedIn16Bits[] = {dna.definition.guiControlNames.size(),
                                           dna.definition.rawControlNames.size(),
                                           dna.definition.jointNames.size(),
                                           dna.definition.blendShapeChannelNames.size(),
                                           dna.definition.animatedMapNames.size(),
                                           dna.definition.meshNames.size()};
    for (const auto size : countedIn16Bits) {
        if (size > std::numeric_limits<std::uint16_t>::max()) {
            status.set(StreamReader::InvalidDataError);
            return false;
        }
    }

    // The components of one table are one list, set by one writer call: their equal length is the table's structure,
    // and the coordinate-system conversion walks all of them by the length of the first
    if (!dna.definition.neutralJointTranslations.sizesMatch() || !dna.definition.neutralJointRotations.sizesMatch()) {
        status.set(StreamReader::InvalidDataError);
        return false;
    }
    for (const auto& mesh : dna.geometry.meshes) {
        if (!mesh.positions.sizesMatch() || !mesh.textureCoordinates.sizesMatch() || !mesh.normals.sizesMatch() ||
            !mesh.layouts.sizesMatch()) {
            status.set(StreamReader::InvalidDataError);
            return false;
        }
        for (const auto& blendShapeTarget : mesh.blendShapeTargets) {
            if (!blendShapeTarget.deltas.sizesMatch()) {
                status.set(StreamReader::InvalidDataError);
                return false;
            }
        }
    }

    // Joint-group structure, checked before coordinate-system conversion rewrites the groups (the converter and the
    // cache population index these arrays by the declared dimensions): the coefficient matrix must cover rows x
    // columns, and the per-LOD row counts must carry one entry per LOD (or none, for a group that is never evaluated)
    // and each stay within the group's rows.
    const auto lodCount = static_cast<std::size_t>(dna.descriptor.lodCount);
    for (const auto& jointGroup : dna.behavior.joints.jointGroups) {
        const auto rowCount = jointGroup.outputIndices.size();
        const auto columnCount = jointGroup.inputIndices.size();
        if (jointGroup.values.size() < rowCount * columnCount) {
            status.set(StreamReader::InvalidDataError);
            return false;
        }
        if ((jointGroup.lods.size() != 0ul) && (jointGroup.lods.size() != lodCount)) {
            status.set(StreamReader::InvalidDataError);
            return false;
        }
        for (const auto lodRowCount : jointGroup.lods) {
            if (static_cast<std::size_t>(lodRowCount) > rowCount) {
                status.set(StreamReader::InvalidDataError);
                return false;
            }
        }
    }

    return true;
}

}  // namespace dna
