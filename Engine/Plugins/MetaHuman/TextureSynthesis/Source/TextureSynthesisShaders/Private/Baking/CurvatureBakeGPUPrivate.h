// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Baking/CurvatureBakeGPU.h"

/**
 * Module-internal helpers of the curvature bake; not exported.
 */
namespace UE::TextureSynthesis::Baking
{
/** Sum of the triangle areas in double precision, in squared mesh units. */
double ComputeSurfaceArea(const FAOBakeMesh& Mesh);

/** Length of the bounding-box diagonal of the positions: float component bounds, the difference in float, the length in double. */
double ComputeBoundingBoxDiagonal(const FAOBakeMesh& Mesh);

/** Painter's stored curvature value for mean curvature c in 1/cm. */
float PainterCurvatureValue(float Curvature, float ConvexBound, float ConcaveBound);
}
