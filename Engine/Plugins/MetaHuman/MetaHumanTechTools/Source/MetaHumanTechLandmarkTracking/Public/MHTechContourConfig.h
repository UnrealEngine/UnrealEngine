// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "FrameTrackingContourData.h"

#define UE_API METAHUMANTECHLANDMARKTRACKING_API

/** The tracking preset excludes brows, iris and teeth, matching the original tracking workflow. */
enum class EMHTechContourPreset
{
	Neutral,
	Tracking
};

class FMHTechContourConfig
{
public:
	UE_API bool Load();
	/** Converts normalized screen_default coordinates to image pixels, scaling X by width and Y by height. */
	UE_API FFrameTrackingContourData GetDefaultContours(FVector2D ImageSize, EMHTechContourPreset Preset = EMHTechContourPreset::Tracking) const;

	const FString& GetVersion() const
	{
		return Version;
	}

private:
	friend class FMHTechContourConfigValidationTest;

	bool Parse(const class FJsonObject& Root);

	FFrameTrackingContourData Defaults;
	FString Version;
	TMap<FString, FVector2D> EndpointDefaults;
};

#undef UE_API
