// Copyright Epic Games, Inc. All Rights Reserved.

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

/**
 * Safe-zone margin for FSlateApplication::SetCustomSafeZone: 2x inset fractions rotated from the recorded
 * orientation to TargetOrientation (quarter turns from landscape, left edge -> top edge per turn).
 */
ENGINE_API FMargin ComputePreviewDeviceSafeZoneMargin(const FPreviewDeviceScreenGeometry& Geometry, int32 TargetOrientation);

#if WITH_EDITOR
class IDeviceProfileSelectorModule;

/**
 * Parses a preview-device Json and mirrors the platform runtime's profile-driven safe-zone overrides
 * Returns false when the Json has no usable geometry.
 */
ENGINE_API bool ResolvePreviewDeviceScreenGeometry(const FString& JsonPath, IDeviceProfileSelectorModule& DPSelector, const FString& DeviceProfileName, bool bLandscape, FPreviewDeviceScreenGeometry& OutGeometry);
#endif // WITH_EDITOR
