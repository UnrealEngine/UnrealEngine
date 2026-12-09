// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "rdf/Descriptor.h"

namespace rdf {

enum class CoordinateSystemTransformPolicy {
    // Keep the coordinate system related data as is (as it was read from the file)
    Preserve,
    // Transform the coordinate system related data into the coordinate system specified in Configuration
    Transform
};

struct Configuration {
    // Specify whether coordinate system related data should be transformed or kept as is.
    CoordinateSystemTransformPolicy coordinateSystemTransformPolicy = CoordinateSystemTransformPolicy::Preserve;
    // The target coordinate system into which data should be transformed.
    // @note used only when coordinateSystemTransformPolicy is set to Transform
    CoordinateSystem coordinateSystem = {Direction::left, Direction::up, Direction::front};
    // The target rotation sequence into which rotations should be transformed.
    // @note used only when coordinateSystemTransformPolicy is set to Transform
    RotationSequence rotationSequence = RotationSequence::xyz;
    // The target rotation signs into which rotations should be transformed.
    // @note used only when coordinateSystemTransformPolicy is set to Transform
    RotationSign rotationSign = {RotationDirection::positive, RotationDirection::positive, RotationDirection::positive};
    // The target face winding order into which faces should be transformed.
    // @note used only when coordinateSystemTransformPolicy is set to Transform
    FaceWindingOrder faceWindingOrder = FaceWindingOrder::ccw;
};

}  // namespace rdf
