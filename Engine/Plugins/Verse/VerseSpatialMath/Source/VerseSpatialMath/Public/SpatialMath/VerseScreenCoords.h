// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Math/Vector2D.h"
#include "SpatialMath/Vector3.h"

/**
 * Pure-math helpers for converting between raw screen pixels (APlayerController space)
 * and Scene Graph UI centimeters (Verse vector3 space).
 *
 * No dependency on player, controller, or the Engine's UI settings — callers are
 * expected to supply the DeviceScaleFactor (a.k.a. DPI scale, typically obtained
 * from UUserInterfaceSettings::GetDPIScaleBasedOnSize or verse::player::GetViewportDPIScale).
 */
namespace VerseScreenCoords
{
	/**
	 * Scene Graph UI pixel↔cm conversion ratio at base device density:
	 * 96 px/in ÷ 2.54 cm/in = 37.7952755906 px/cm. Multiplied by the DeviceScaleFactor
	 * for the final per-client ratio.
	 */
	constexpr double PixelsPerCmAtBaseDensity = 96.0 / 2.54;

	/**
	 * Convert a pixel position to a Verse vector3 in screen-space cm.
	 * Screen pixel Y grows downward but the Verse `Up` field is meant to grow upward,
	 * so the Up component is negated: pixel (+x, +y) → {Forward=0, Left=+x_cm, Up=-y_cm}.
	 */
	UE_REWRITE FVVector3 PixelsToCm(const FVector2D& PixelPos, const float DeviceScaleFactor)
	{
		const double PixelsPerCm = PixelsPerCmAtBaseDensity * DeviceScaleFactor;
		const double InvScale = PixelsPerCm > 0.0 ? 1.0 / PixelsPerCm : 1.0;
		return FVVector3{
			/*Forward=*/ 0.0,
			/*Left=*/    PixelPos.X * InvScale,
			/*Up=*/     -PixelPos.Y * InvScale,
		};
	}

	/**
	 * Inverse of PixelsToCm: reads Left as pixel X and negates Up back to pixel Y (+down).
	 */
	UE_REWRITE FVector2D CmToPixels(const FVVector3& CmPos, const float DeviceScaleFactor)
	{
		const double Scale = PixelsPerCmAtBaseDensity * DeviceScaleFactor;
		return FVector2D{ CmPos.Left * Scale, -CmPos.Up * Scale };
	}

	/**
	 * Convert a pixel size to a Verse vector3 in screen-space cm.
	 * Same as PixelsToCm but doesn't negate Y
	 */
	UE_REWRITE FVVector3 SizePixelsToCm(const FVector2D& PixelPos, const float DeviceScaleFactor)
	{
		const double PixelsPerCm = PixelsPerCmAtBaseDensity * DeviceScaleFactor;
		const double InvScale = PixelsPerCm > 0.0 ? 1.0 / PixelsPerCm : 1.0;
		return FVVector3{
			/*Forward=*/ 0.0,
			/*Left=*/    PixelPos.X * InvScale,
			/*Up=*/      PixelPos.Y * InvScale,
		};
	}

	/**
	 * Inverse of SizePixelsToCm
	 */
	UE_REWRITE FVector2D SizeCmToPixels(const FVVector3& CmPos, const float DeviceScaleFactor)
	{
		const double Scale = PixelsPerCmAtBaseDensity * DeviceScaleFactor;
		return FVector2D{ CmPos.Left * Scale, CmPos.Up * Scale };
	}
}
