// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "dnacalib/Defs.h"
#include "dnacalib/types/Aliases.h"

namespace dnac2 {

template<typename RotationUnit>
struct JointTransformation {
    fvec3 translation;
    RotationUnit rotation;
    fvec3 scale;

    JointTransformation() :
        translation{},
        rotation{},
        scale{} {
    }

    JointTransformation(fvec3 translation_, RotationUnit rotation_, fvec3 scale_) :
        translation{translation_},
        rotation{rotation_},
        scale{scale_} {
    }

    JointTransformation<RotationUnit>& operator+=(const JointTransformation<RotationUnit>& rhs) {
        translation += rhs.translation;
        rotation += rhs.rotation;
        scale += rhs.scale;
        return *this;
    }

    JointTransformation<RotationUnit>& operator-=(const JointTransformation<RotationUnit>& rhs) {
        translation -= rhs.translation;
        rotation -= rhs.rotation;
        scale -= rhs.scale;
        return *this;
    }

    JointTransformation<RotationUnit>& operator*=(float rhs) {
        translation *= rhs;
        rotation *= rhs;
        scale *= rhs;
        return *this;
    }

    JointTransformation<RotationUnit>& operator/=(float rhs) {
        translation /= rhs;
        rotation /= rhs;
        scale /= rhs;
        return *this;
    }
};

template<typename RotationUnit>
inline JointTransformation<RotationUnit> operator+(JointTransformation<RotationUnit> lhs,
                                                   const JointTransformation<RotationUnit>& rhs) {
    return (lhs += rhs);
}

template<typename RotationUnit>
inline JointTransformation<RotationUnit> operator-(JointTransformation<RotationUnit> lhs,
                                                   const JointTransformation<RotationUnit>& rhs) {
    return (lhs -= rhs);
}

template<typename RotationUnit>
inline JointTransformation<RotationUnit> operator*(JointTransformation<RotationUnit> lhs, float rhs) {
    return (lhs *= rhs);
}

template<typename RotationUnit>
inline JointTransformation<RotationUnit> operator/(JointTransformation<RotationUnit> lhs, float rhs) {
    return (lhs /= rhs);
}

template<typename RotationUnit>
inline bool operator==(const JointTransformation<RotationUnit>& lhs, const JointTransformation<RotationUnit>& rhs) {
    return (lhs.translation == rhs.translation && lhs.rotation == rhs.rotation);
}

template<typename RotationUnit>
inline bool operator!=(const JointTransformation<RotationUnit>& lhs, const JointTransformation<RotationUnit>& rhs) {
    return !(lhs == rhs);
}

using JointTransformationRad = JointTransformation<rad3>;
using JointTransformationDeg = JointTransformation<deg3>;

}  // namespace dnac2
