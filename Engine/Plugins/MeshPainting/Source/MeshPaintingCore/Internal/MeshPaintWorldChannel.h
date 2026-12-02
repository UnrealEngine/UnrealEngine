// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "Math/Box2D.h"
#include "Math/Color.h"
#include "Math/IntPoint.h"
#include "Math/IntRect.h"
#include "Math/Vector.h"
#include "Math/Vector2D.h"

namespace UE::MeshPaintingCore
{
	/**
	 * Planar projection of world XY onto a texture, as a UMeshPaintChannelSet channel describes it.
	 * The same math is in the World Channel visualize material and in NaniteVisualize.usf, keep them in step.
	 */
	struct FMeshPaintWorldChannelMapping
	{
		/** World units per UV unit. */
		FVector2D UVToWorldScale = FVector2D::One();
		/** UV offset added after scaling from world into UV space. */
		FVector2D WorldToUVBias = FVector2D::Zero();
		/** UV rect the channel owns. Paint never leaves it. */
		FVector2D ClampUVMin = FVector2D::Zero();
		FVector2D ClampUVMax = FVector2D::One();
		bool bWriteRed = false;
		bool bWriteGreen = false;
		bool bWriteBlue = false;
		bool bWriteAlpha = false;

		MESHPAINTINGCORE_API FVector2D WorldToUV(FVector const& InWorldPosition) const;

		/** World XY of the centre of a texel. */
		MESHPAINTINGCORE_API FVector2D TexelCentreToWorldXY(FIntPoint const& InTexel, FIntPoint const& InTextureSize) const;

		/** The texels whose centre is inside the clamp rect. */
		MESHPAINTINGCORE_API FIntRect GetClampTexelRect(FIntPoint const& InTextureSize) const;

		/** Texels a dab can reach, clipped to the clamp rect. Holds the texel under the centre when it is inside, however small the radius. Empty when the dab misses the clamp rect. */
		MESHPAINTINGCORE_API FIntRect GetDabTexelRect(FVector const& InCentre, const double InRadius, FIntPoint const& InTextureSize) const;

		/** World XY rect of the clamp rect. */
		MESHPAINTINGCORE_API FBox2D GetClampWorldRect() const;

		/** 1 for each channel written. */
		MESHPAINTINGCORE_API FLinearColor GetWriteMask() const;
	};
}
