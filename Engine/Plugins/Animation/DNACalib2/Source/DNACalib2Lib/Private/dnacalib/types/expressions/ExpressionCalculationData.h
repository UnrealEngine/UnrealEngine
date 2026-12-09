// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "dnacalib/types/deformers/SkinWeightDeformer.h"
#include "dnacalib/types/expressions/RawCalculationData.h"
#include "dnacalib/types/expressions/functions/ExpressionFunction.h"

namespace dnac2 {
// TODO: In the future, if needed, we could think about removing neutral versions that are no longer used by any expression. Keep
// in mind that, when you e.g. set new neutral head mesh, and then teeth mesh, if none of the expressions were calculated in
// between, those meshes will be set to the same version of the neutral meshes vector. In other words, that is a legitimate
// situation where a version's expression count is zero, but that version shouldn't be removed.
template<typename T>
struct VersionedData {
    std::uint16_t version;
    std::uint16_t expressionCount;
    T data;
};

struct ExpressionCalculationData {
    explicit ExpressionCalculationData(MemoryResource* memRes) :
        neutralMeshes{memRes},
        neutralJoints{memRes},
        skinWeights{memRes},
        splitMaps{memRes},
        splitJoints{memRes},
        jointGroups{memRes},
        isUnitDegree{true},
        rotationSequence{tdm::rot_seq::xyz},
        rotationSigns{tdm::rot_dir::positive, tdm::rot_dir::positive, tdm::rot_dir::positive} {
    }

    std::uint16_t getMeshCount() const {
        assert(!neutralMeshes.empty());
        return static_cast<std::uint16_t>(neutralMeshes.back().data.size());
    }

    std::uint16_t getJointCount() const {
        assert(!neutralJoints.empty());
        return static_cast<std::uint16_t>(neutralJoints.back().data.size());
    }

    Vector<VersionedData<Vector<Mesh>>> neutralMeshes;
    Vector<VersionedData<Vector<Joint>>> neutralJoints;
    Vector<VersionedData<Vector<Matrix<SkinWeightDeformer::Influence>>>> skinWeights;
    Vector<SplitMap> splitMaps;
    Vector<SplitJoint> splitJoints;
    Matrix<std::uint16_t> jointGroups;
    bool isUnitDegree;
    tdm::rot_seq rotationSequence;
    tdm::rot_sign rotationSigns;
};

}  // namespace dnac2
