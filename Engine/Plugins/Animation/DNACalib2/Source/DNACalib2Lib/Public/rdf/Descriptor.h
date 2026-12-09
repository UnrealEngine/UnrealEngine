// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include <cstdint>

namespace rdf {

enum class TranslationUnit : std::uint16_t {
    cm,
    m
};

enum class RotationUnit : std::uint16_t {
    degrees,
    radians
};

enum class Direction : std::uint16_t {
    left,
    right,
    up,
    down,
    front,
    back
};

struct CoordinateSystem {
    Direction xAxis;
    Direction yAxis;
    Direction zAxis;
};

inline bool operator==(const CoordinateSystem& lhs, const CoordinateSystem& rhs) {
    return (lhs.xAxis == rhs.xAxis) && (lhs.yAxis == rhs.yAxis) && (lhs.zAxis == rhs.zAxis);
}

inline bool operator!=(const CoordinateSystem& lhs, const CoordinateSystem& rhs) {
    return !(lhs == rhs);
}

// Enumerators are ordinally identical to tdm::rot_seq
enum class RotationSequence : std::uint16_t {
    xyz,
    xzy,
    yxz,
    yzx,
    zxy,
    zyx
};

// Enumerator values are identical to tdm::rot_dir
enum class RotationDirection : std::int16_t {
    negative = -1,
    positive = 1
};

struct RotationSign {
    RotationDirection x;
    RotationDirection y;
    RotationDirection z;
};

inline bool operator==(const RotationSign& lhs, const RotationSign& rhs) {
    return (lhs.x == rhs.x) && (lhs.y == rhs.y) && (lhs.z == rhs.z);
}

inline bool operator!=(const RotationSign& lhs, const RotationSign& rhs) {
    return !(lhs == rhs);
}

enum class FaceWindingOrder : std::uint16_t {
    ccw,
    cw
};

}  // namespace rdf
