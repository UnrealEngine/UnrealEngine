// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "OrientedBoxTypes.h"
#include "ShaderParameterMacros.h"
#include "Math/Box.h"
#include "Math/Vector.h"
#include "Math/Vector2D.h"
#include "Math/Vector4.h"

class AActor;
class UPrimitiveComponent;

namespace UE::Water
{
	/** Enclose registered actor components in the actor's yaw frame. Returns invalid bounds if any participating component has a zero scale axis. */
	WATER_API Geometry::FOrientedBox3d MakeInputBoundsFromActor(const AActor& Actor);
	/** Enclose a component in the supplied world yaw frame. Returns invalid bounds if the component has a zero scale axis. */
	WATER_API Geometry::FOrientedBox3d MakeInputBoundsFromComponent(const UPrimitiveComponent& Component, double YawDegrees);
	/** Map a world position to the box's local XY texture coordinates. Degenerate axes map to the texture center. */
	WATER_API FVector2D GetInputBoundsUV(const Geometry::FOrientedBox3d& Bounds, const FVector& Position);
}

/** Target-independent footprint and weight, in the dispatch's translated world space. */
BEGIN_GLOBAL_SHADER_PARAMETER_STRUCT(FWaterInputBoundsParameters, WATER_API)
	SHADER_PARAMETER(FVector2f, BoxCenterViewRelative)
	SHADER_PARAMETER(FVector2f, BoxHalfExtent)
	SHADER_PARAMETER(FVector2f, BoxAxisX)
	SHADER_PARAMETER(float, Feather)
	// Authored weight scaled by the per-frame input weight.
	SHADER_PARAMETER(float, Weight)
	SHADER_PARAMETER(uint32, BoundsMode)  // values match WATER_INPUT_BOUNDS_MODE_* in WaterInputBounds.ush
	SHADER_PARAMETER(uint32, NumBoundsSplinePoints)
	// xy = position (view-relative); zw = ribbon band width (cm) and wave scale (unused in area mode).
	SHADER_PARAMETER_RDG_BUFFER_SRV(StructuredBuffer<float4>, BoundsSplinePointsViewRelative)
END_GLOBAL_SHADER_PARAMETER_STRUCT()
