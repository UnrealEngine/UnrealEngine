// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Layout/Margin.h"

/** Rounded-corner slot; the values match the 0..3 order device Jsons and telemetry serialize. */
enum class EPreviewDeviceCornerPosition : uint8
{
	TopLeft = 0,
	TopRight = 1,
	BottomRight = 2,
	BottomLeft = 3,
};

/**
 * Physical screen geometry of a preview device: rounded corners, camera cutouts, and safe-area insets.
 * Insets are 0..1 fractions; corners/cutouts are native-orientation pixels in ResolutionX x ResolutionY space.
 */
struct FPreviewDeviceScreenGeometry
{
	int32 ResolutionX = 0;
	int32 ResolutionY = 0;
	float InsetsLeft = 0.0f;
	float InsetsTop = 0.0f;
	float InsetsRight = 0.0f;
	float InsetsBottom = 0.0f;

	struct FRoundedCorner
	{
		EPreviewDeviceCornerPosition Position = EPreviewDeviceCornerPosition::TopLeft;
		float Radius = 0.0f;
		float CenterX = 0.0f;
		float CenterY = 0.0f;
	};
	struct FCutout
	{
		float Left = 0.0f;
		float Top = 0.0f;
		float Right = 0.0f;
		float Bottom = 0.0f;
	};

	TArray<FRoundedCorner> RoundedCorners;
	TArray<FCutout> Cutouts;

	bool IsSet() const
	{
		return ResolutionX > 0 && ResolutionY > 0;
	}
};

/** Parses the top-level geometry fields of a preview device Json file. Returns false on read/parse failure. */
ENGINE_API bool ParsePreviewDeviceGeometryJson(const FString& JsonPath, FPreviewDeviceScreenGeometry& OutGeometry);

/** Wraps a quarter-turn count into 0..3, so negative and out-of-range orientations still land on a real screen orientation. */
inline int32 NormalizePreviewDeviceOrientation(int32 TargetOrientation)
{
	return ((TargetOrientation % 4) + 4) % 4;
}

/** Quarter turns from the geometry's recorded orientation to TargetOrientation, left edge -> top edge per turn. */
ENGINE_API int32 ComputePreviewDeviceRotationSteps(const FPreviewDeviceScreenGeometry& Geometry, int32 TargetOrientation);

/** Where the device screen lands inside SPreviewDeviceOverlay's own rect once letterboxed and rotated. */
struct FPreviewDeviceScreenPlacement
{
	/** Letterboxed screen rect, in the overlay's local space. */
	FVector2f Origin = FVector2f::ZeroVector;
	FVector2f Size = FVector2f::ZeroVector;
	int32 RotationSteps = 0;
	/** Overlay-local units per device pixel along each screen axis, with the rotation's axis swap applied. */
	float ScaleX = 1.0f;
	float ScaleY = 1.0f;
};

/** The placement SPreviewDeviceOverlay paints into*/
ENGINE_API FPreviewDeviceScreenPlacement ComputePreviewDeviceScreenPlacement(const FPreviewDeviceScreenGeometry& Geometry, int32 TargetOrientation, float ScreenAspect, FVector2f DeviceOverlayLocalSize);

/**
 * Safe-zone margin for FSlateApplication::SetCustomSafeZone: 2x inset fractions rotated from the recorded
 * orientation to TargetOrientation (quarter turns from landscape, left edge -> top edge per turn).
 */
ENGINE_API FMargin ComputePreviewDeviceSafeZoneMargin(const FPreviewDeviceScreenGeometry& Geometry, int32 TargetOrientation);

/** Inset from SPreviewDeviceOverlay's own edges that keeps corner-anchored UI inside the screen rect and clear of its corners. */
ENGINE_API FMargin ComputePreviewDeviceOverlayContentMargin(const FPreviewDeviceScreenGeometry& Geometry, int32 TargetOrientation, float ScreenAspect, FVector2f DeviceOverlayLocalSize);

#if WITH_EDITOR
class IDeviceProfileSelectorModule;

/**
 * Parses a preview-device Json and mirrors the platform runtime's profile-driven safe-zone overrides
 * Returns false when the Json has no usable geometry.
 */
ENGINE_API bool ResolvePreviewDeviceScreenGeometry(const FString& JsonPath, IDeviceProfileSelectorModule& DPSelector, const FString& DeviceProfileName, bool bLandscape, FPreviewDeviceScreenGeometry& OutGeometry);
#endif // WITH_EDITOR
