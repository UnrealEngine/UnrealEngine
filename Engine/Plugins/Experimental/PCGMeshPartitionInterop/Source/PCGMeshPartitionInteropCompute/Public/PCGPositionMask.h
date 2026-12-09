// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Math/MathFwd.h"
#include "RenderGraphFwd.h"

class FRDGBuilder;

namespace UE::MeshPartition::PCGPositionMask
{
	/** Analyzes a local-position texture and generates a mask indicating which texels, transformed to world space, are inside the given world-space XYZ bounds. */
	PCGMESHPARTITIONINTEROPCOMPUTE_API bool AddPositionMaskPass(
		FRDGBuilder& GraphBuilder,
		FRDGTextureRef PositionTexture,
		FRDGTextureRef OutputMaskTexture,
		const FMatrix44f& LocalToWorld,
		const FVector3f& BoundsMin,
		const FVector3f& BoundsMax,
		float TexelSize);
} // namespace UE::MeshPartition::PCGPositionMask
