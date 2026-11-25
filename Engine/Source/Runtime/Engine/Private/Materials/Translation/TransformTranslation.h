// Copyright Epic Games, Inc. All Rights Reserved.

// Translation of the transforms between the spaces of a material: tangent, local, world, view, camera, instance,
// particle, periodic world and first person.

#pragma once

#if WITH_EDITOR

#include "MaterialShared.h"
#include "MIR/MIRValues.h"
#include "SceneTypes.h"

class FMaterialEmitter;

namespace MaterialTranslation
{

// Transforms InputValue, a vector or a position (bIsPositionTransform), from TransformSourceBasis to TransformDestBasis.
// A scalar in tangent space is a height along the normal. Returns a float3, or a double3 for a position in world space.
// The periodic world and first person bases need PeriodicWorldTileSizeValue and FirstPersonInterpolationAlphaValue.
MIR::FValueRef EmitTransformVector(FMaterialEmitter& Em, MIR::FValueRef InputValue, EMaterialCommonBasis TransformSourceBasis, EMaterialCommonBasis TransformDestBasis,
	bool bIsPositionTransform, MIR::FValueRef PeriodicWorldTileSizeValue, MIR::FValueRef FirstPersonInterpolationAlphaValue);

} // namespace MaterialTranslation

#endif // WITH_EDITOR
