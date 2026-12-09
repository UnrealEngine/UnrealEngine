// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "dnacalib/TypeDefs.h"
#include "dnacalib/types/CorrectiveBlendShape.h"
#include "dnacalib/types/JointTransformation.h"
#include "dnacalib/types/Mesh.h"

namespace dnac2 {

struct SplitMap {
    using allocator_type = PolyAllocator<float>;

    std::uint16_t meshIndex;
    Vector<float> weights;

    explicit SplitMap(const allocator_type& allocator) :
        meshIndex{},
        weights{allocator} {
    }

    SplitMap(const SplitMap& rhs, const allocator_type& allocator) :
        meshIndex{rhs.meshIndex},
        weights{rhs.weights.begin(), rhs.weights.end(), allocator} {
    }

    SplitMap(std::uint16_t meshIndex_, ConstArrayView<float> weights_, const allocator_type& allocator) :
        meshIndex{meshIndex_},
        weights{weights_.begin(), weights_.end(), allocator} {
    }
};

struct SplitJoint {
    std::uint16_t jointGroupIndex;
    float multiplier;
    rad3 rotation;
};

struct RawPhase {
    using allocator_type = PolyAllocator<std::uint16_t>;

    Vector<JointTransformationRad> joints;
    Vector<Mesh> sculpts;
    Vector<CorrectiveBlendShape> correctiveBlendShapes;
    Vector<JointTransformationRad> lastCleanJoints;
    Vector<CorrectiveBlendShape> lastCleanCorrectiveBlendShapes;

    explicit RawPhase(const allocator_type& allocator) :
        joints{allocator},
        sculpts{allocator},
        correctiveBlendShapes{allocator},
        lastCleanJoints{allocator},
        lastCleanCorrectiveBlendShapes{allocator} {
    }

    RawPhase(const RawPhase& rhs, const allocator_type& allocator) :
        joints{rhs.joints, allocator},
        sculpts{rhs.sculpts, allocator},
        correctiveBlendShapes{rhs.correctiveBlendShapes, allocator},
        lastCleanJoints{rhs.lastCleanJoints, allocator},
        lastCleanCorrectiveBlendShapes{rhs.lastCleanCorrectiveBlendShapes, allocator} {
    }

    RawPhase(RawPhase&& rhs, const allocator_type& allocator) :
        joints{std::move(rhs.joints), allocator},
        sculpts{std::move(rhs.sculpts), allocator},
        correctiveBlendShapes{std::move(rhs.correctiveBlendShapes), allocator},
        lastCleanJoints{std::move(rhs.lastCleanJoints), allocator},
        lastCleanCorrectiveBlendShapes{std::move(rhs.lastCleanCorrectiveBlendShapes), allocator} {
    }
};

struct RawExpression {
    using allocator_type = PolyAllocator<std::uint16_t>;
    using Phase = RawPhase;

    String<char> name;
    std::uint16_t controlIndex;
    bool exportedToRig;
    Vector<std::uint16_t> meshIndices;
    Vector<Phase> phases;
    Vector<DeformationType> deformationTypes;
    std::uint16_t neutralMeshesVersion;
    std::uint16_t neutralJointsVersion;
    std::uint16_t skinWeightsVersion;
    Vector<std::uint16_t> affectedJoints;

    explicit RawExpression(const allocator_type& allocator) :
        name{allocator},
        controlIndex{},
        exportedToRig{},
        meshIndices{allocator},
        phases{allocator},
        deformationTypes{allocator},
        neutralMeshesVersion{},
        neutralJointsVersion{},
        skinWeightsVersion{},
        affectedJoints{allocator} {
    }

    RawExpression(const RawExpression& rhs, const allocator_type& allocator) :
        name{rhs.name, allocator},
        controlIndex{rhs.controlIndex},
        exportedToRig{rhs.exportedToRig},
        meshIndices{rhs.meshIndices, allocator},
        phases{rhs.phases, allocator},
        deformationTypes{rhs.deformationTypes, allocator},
        neutralMeshesVersion{rhs.neutralMeshesVersion},
        neutralJointsVersion{rhs.neutralJointsVersion},
        skinWeightsVersion{rhs.skinWeightsVersion},
        affectedJoints{rhs.affectedJoints, allocator} {
    }
};

}  // namespace dnac2
