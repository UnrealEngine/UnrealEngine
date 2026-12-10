// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Math/Vector2D.h"

/** World-space coverage of a square render target. WorldExtent is the full width in centimetres. */
struct FWaterRenderTargetPlacement
{
	FVector2D WorldPosition = FVector2D::ZeroVector;
	float WorldExtent = 1.0f;
	int32 ZoneIndex = INDEX_NONE;
};
