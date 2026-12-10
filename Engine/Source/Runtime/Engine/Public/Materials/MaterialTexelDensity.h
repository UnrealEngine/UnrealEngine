// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"

#if WITH_EDITOR

struct FMeshDescription;
namespace UE::Geometry { class FDynamicMesh3; }

/**
 * Texel-density / texture-size helper math, used when computing material proxy texture sizes.
 * Lives in Engine (rather than the editor-only MaterialUtilities module) because it is pure utility
 * math over plain parameters and one helper relies on Engine's ComputeBoundsScreenSize.
 */
class FMaterialTexelDensity
{
public:
	/** Compute the required texel density (per METER) to represent objects of the given world-space radius at the given screen size. */
	static ENGINE_API float ComputeRequiredTexelDensityFromScreenSize(const float InScreenSize, float InWorldSpaceRadius);

	/** Compute the required texel density (per METER) to represent objects of the given world-space radius at the given draw distance. */
	static ENGINE_API float ComputeRequiredTexelDensityFromDrawDistance(const float InDrawDistance, float InWorldSpaceRadius);

	/** Compute the texture size needed to achieve a target texel density for the given mesh. */
	static ENGINE_API int32 GetTextureSizeFromTargetTexelDensity(const FMeshDescription& InMesh, float InTargetTexelDensity);

	/** Compute the texture size needed to achieve a target texel density for the given mesh. */
	static ENGINE_API int32 GetTextureSizeFromTargetTexelDensity(const UE::Geometry::FDynamicMesh3& Mesh, float TargetTexelDensity);

	/** Compute the texture size needed to achieve a target texel density, given world- and UV-space areas. */
	static ENGINE_API int32 GetTextureSizeFromTargetTexelDensity(double InMesh3DArea, double InMeshUVArea, double InTargetTexelDensity);
};

#endif // WITH_EDITOR
