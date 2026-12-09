// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "rdf/Configuration.h"
#include "rdf/types/Aliases.h"

namespace rdf {

struct RigDefinition;

// Converts coordinate system dependent data of a RigDefinition in-place into the
// target conventions specified at construction time.
//
// Data intentionally not converted:
// - Joint radius: a scalar length, invariant under change of basis
// - RBF solver, Twist, Swing data: contain only joint indices and per-attribute enums, no per-axis values
// - Symmetry sides: anatomical left/right, not tied to the coordinate system
class CoordinateSystemConverter {
public:
    CoordinateSystemConverter(const CoordinateSystem& dstCoordinateSystem_,
                              RotationSequence dstRotationSequence_,
                              const RotationSign& dstRotationSigns_,
                              FaceWindingOrder dstFaceWindingOrder_,
                              MemoryResource* memRes_);
    void convert(RigDefinition& rigDefinition);

private:
    CoordinateSystem dstCoordinateSystem;
    RotationSequence dstRotationSequence;
    RotationSign dstRotationSigns;
    FaceWindingOrder dstFaceWindingOrder;
};

}  // namespace rdf
