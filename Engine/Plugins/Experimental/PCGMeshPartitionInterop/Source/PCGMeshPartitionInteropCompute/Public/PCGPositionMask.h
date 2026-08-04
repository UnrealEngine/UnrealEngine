// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Math/MathFwd.h"
#include "RenderGraphFwd.h"

class FRDGBuilder;

namespace UE::MeshPartition::PCGPositionMask
{
	/** Analyzes a local-position texture and generates a mask indicating which texels, transformed to world space, are inside the given world-space XY bounds. */
	PCGMESHPARTITIONINTEROPCOMPUTE_API bool AddPositionMaskPass(
		FRDGBuilder& GraphBuilder,
		FRDGTextureRef PositionTexture,
		FRDGTextureRef OutputMaskTexture,
		const FMatrix44f& LocalToWorld,
		const FVector2f& BoundsMin,
		const FVector2f& BoundsMax,
		float TexelSize);
} // namespace UE::MeshPartition::PCGPositionMask
