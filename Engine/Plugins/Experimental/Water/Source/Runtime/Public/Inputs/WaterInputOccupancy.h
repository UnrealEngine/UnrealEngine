// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Math/IntPoint.h"
#include "Math/Vector2D.h"
#include "UObject/ObjectMacros.h"
#include "UObject/ObjectPtr.h"

#include "WaterInputOccupancy.generated.h"

class UTexture2D;

/** Saved mask of an input's footprint, used to skip wave calculations in atlas tiles that contain no part of the input.
 *  Stores the texture and its mapping to the input's local space, plus a geometry hash and dirty flag to track whether the bake is current. */
USTRUCT()
struct FWaterInputOccupancy
{
	GENERATED_BODY()

	/** Single-channel footprint mask: zero means empty, 255 means occupied. Each coarser mip keeps any occupancy in its covered cells. */
	UPROPERTY(VisibleAnywhere, Category = "Water|Occupancy", meta = (DisplayName = "Occupancy Texture", EditCondition = "Water.WaterInputsSubsystem.IsWaterAtlasEnabled", EditConditionHides))
	TObjectPtr<UTexture2D> Texture;

	/** Lower corner of the texture's base grid in the baked mesh's local XY coordinates. */
	UPROPERTY()
	FVector2D Origin = FVector2D::ZeroVector;

	/** Width of one base-mip texel in mesh-local units; the bake may increase this to stay within its texture resolution limit. */
	UPROPERTY()
	double LocalCellSize = 1.0;

	/** Width and height of the base mip in texels. */
	UPROPERTY()
	FIntPoint Resolution = FIntPoint::ZeroValue;

	/** Hash of the source triangles and requested local cell size, used to reuse the saved texture when the bake inputs are unchanged. */
	UPROPERTY()
	uint32 GeometryHash = 0;

	/** True when the saved bake may be stale. Tile culling ignores the mask until rebuilding or a matching geometry hash confirms it is current. */
	UPROPERTY()
	bool bNeedsRebuild = false;
};
