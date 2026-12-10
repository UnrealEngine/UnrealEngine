// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Math/Box2D.h"
#include "Math/Color.h"
#include "Math/IntPoint.h"
#include "Math/IntRect.h"
#include "Math/Vector.h"
#include "Math/Vector2D.h"

#define UE_API MESHPAINTINGCORE_API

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

		UE_API FVector2D WorldToUV(FVector const& InWorldPosition) const;

		/** World XY of the centre of a texel. */
		UE_API FVector2D TexelCentreToWorldXY(FIntPoint const& InTexel, FIntPoint const& InTextureSize) const;

		/** The texels whose centre is inside the clamp rect. */
		UE_API FIntRect GetClampTexelRect(FIntPoint const& InTextureSize) const;

		/** Texels a dab can reach, clipped to the clamp rect. Holds the texel under the centre when it is inside, however small the radius. Empty when the dab misses the clamp rect. */
		UE_API FIntRect GetDabTexelRect(FVector const& InCentre, const double InRadius, FIntPoint const& InTextureSize) const;

		/** World XY rect of the clamp rect. */
		UE_API FBox2D GetClampWorldRect() const;

		/** 1 for each channel written. */
		UE_API FLinearColor GetWriteMask() const;
	};
}

#undef UE_API
