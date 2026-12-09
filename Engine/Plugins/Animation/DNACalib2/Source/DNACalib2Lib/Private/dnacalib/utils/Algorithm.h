// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "dnacalib/TypeDefs.h"
#include "dnacalib/types/Joint.h"

#include <cassert>

namespace dnac2 {

inline tdm::fmat4 getTransformationMatrix(const tdm::fvec3& translation,
                                          const tdm::frad3& rotation,
                                          tdm::rot_seq rotationSeq,
                                          const tdm::rot_sign& rotationSigns,
                                          const tdm::fvec3& scale = {1.0f, 1.0f, 1.0f}) {
    return tdm::scale(scale) * tdm::rotate(rotation, rotationSeq, rotationSigns) * tdm::translate(translation);
}

inline fmat4 extractTranslationMatrix(const fmat4& transformationMatrix) {
    auto t = fmat4::identity();
    t(3, 0) = transformationMatrix(3, 0);
    t(3, 1) = transformationMatrix(3, 1);
    t(3, 2) = transformationMatrix(3, 2);
    return t;
}

inline fvec3 extractScaleVector(const fmat4& transformationMatrix) {
    const auto& m = transformationMatrix;
    const float sx = fvec3{m(0, 0), m(0, 1), m(0, 2)}.length();
    const float sy = fvec3{m(1, 0), m(1, 1), m(1, 2)}.length();
    const float sz = fvec3{m(2, 0), m(2, 1), m(2, 2)}.length();
    return {sx, sy, sz};
}

inline fmat4 extractRotationMatrix(const fmat4& transformationMatrix) {
    auto r = transformationMatrix;
    r(3, 0) = 0.0f;
    r(3, 1) = 0.0f;
    r(3, 2) = 0.0f;
    const auto scaleVector = extractScaleVector(transformationMatrix);
    assert(scaleVector[0] != 0.0f && scaleVector[1] != 0.0f && scaleVector[2] != 0.0f);
    const auto scale = tdm::scale(scaleVector);
    const auto inverseScale = tdm::inverse(scale);
    return inverseScale * r;
}

inline fvec3 extractTranslationVector(const fmat4& transformationMatrix) {
    return {transformationMatrix(3, 0), transformationMatrix(3, 1), transformationMatrix(3, 2)};
}

inline rad3 extractRotationVector(const fmat4& transformationMatrix,
                                  tdm::rot_seq rotationSeq,
                                  const tdm::rot_sign& rotationSigns) {
    const auto r = extractRotationMatrix(transformationMatrix);
    const tdm::fmat3 rotation = r.submat<3, 3>(0, 0);
    return tdm::mat2euler(rotation, rotationSeq, rotationSigns);
}

inline void applyDeltaToJoint(Joint& joint, const fvec3& deltaTranslation, const rad3& deltaRotation, const fvec3& deltaScale) {
    auto translation = joint.getTranslation();
    auto rotation = joint.getRotation();
    auto scale = joint.getScale();

    translation += deltaTranslation;
    scale += deltaScale;

    const auto rotSeq = joint.getRotationSequence();
    const auto rotSigns = joint.getRotationSigns();
    const auto newRotationMatrix = tdm::rotate(deltaRotation, rotSeq, rotSigns) * tdm::rotate(rotation, rotSeq, rotSigns);
    const auto newRotation = extractRotationVector(newRotationMatrix, rotSeq, rotSigns);
    joint.setLocalPose(translation, newRotation, scale);
}

}  // namespace dnac2
