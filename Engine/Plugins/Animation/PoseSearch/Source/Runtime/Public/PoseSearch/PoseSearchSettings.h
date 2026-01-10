// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Engine/DeveloperSettings.h"
#include "PoseSearchSettings.generated.h"

/** Default PoseSearch settings. */
UCLASS(Config=Engine, defaultconfig, meta=(DisplayName="Pose Search"), MinimalAPI)
class UPoseSearchSettings : public UDeveloperSettings
{
	GENERATED_BODY()

	UPoseSearchSettings();

public:
	static const UPoseSearchSettings& Get();

	/** Initial size for the interaction availabilities buffer */
	UPROPERTY(EditAnywhere, config, Category = "Interaction", meta = (ClampMin = "0"))
	int32 AvailabilitiesBufferSize = 8;
};