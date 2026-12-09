// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include <cstdint>

namespace rdf {

enum class ExpressionType : std::uint16_t {
    Main = 1,
    Split = 2,
    Complex = 3,
    Target = 4,
    Corrective = 5,
    RBFPose = 6,
    Unspecified = static_cast<std::uint16_t>(-1)
};

enum class DeformationType : std::uint16_t {
    JointsOnly = 1,
    BlendShapesOnly = 2,
    JointsAndBlendShapes = 3,
    Unspecified = static_cast<std::uint16_t>(-1)
};

enum class ExpressionFunctionType : std::uint16_t {
    NoOperation = 0,
    Split = 1,
    Subtract = 2,
    Sum = 10,
    Phase = 11,
    Unspecified = static_cast<std::uint16_t>(-1)
};

}  // namespace rdf
