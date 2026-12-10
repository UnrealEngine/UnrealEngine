// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "RHIResources.h"
#include "Inputs/WaterInputProxy.h"
#include "Math/IntPoint.h"
#include "Math/Transform.h"

/** Culls input tiles against a local-space occupancy texture with conservative max mips. */
class FWaterInputOccupancyTileCuller final : public FWaterInputTileCuller
{
public:
	/** Use an immutable mask with its mesh-to-world transform and baked grid layout. */
	FWaterInputOccupancyTileCuller(FTextureReferenceRHIRef InTexture, const FTransform& InTransform, FVector2D InOrigin, double InCellSize, FIntPoint InResolution);

	/** Return false to request bounds-only culling when the mask or transform cannot be used. */
	virtual bool TryCullTiles_RenderThread(FRDGBuilder& GraphBuilder, const FWaterInputTileCullData& CullData) const override;

private:
	/** Keeps the reference alive independently of the UObject. The texture must remain immutable for this culler's lifetime. */
	FTextureReferenceRHIRef Texture;

	/** Transform from the baked mesh's local space to world space. */
	FTransform Transform;

	/** Lower corner of the mask grid in mesh-local XY. */
	FVector2D Origin;

	/** Width of one base-mip cell in mesh-local units. */
	double CellSize = 1.0;

	/** Mask dimensions in base-mip texels. */
	FIntPoint Resolution = FIntPoint::ZeroValue;
};
