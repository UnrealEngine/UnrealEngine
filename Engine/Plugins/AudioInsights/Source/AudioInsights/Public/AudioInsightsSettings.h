// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Engine/DeveloperSettings.h"
#include "LoudnessMeterSettings.h"
#include "Settings/OutputMeterDashboardSettings.h"

#include "AudioInsightsSettings.generated.h"

#define UE_API AUDIOINSIGHTS_API

UCLASS(MinimalAPI, config = AudioInsights)
class UAudioInsightsSettings : public UDeveloperSettings
{
	GENERATED_BODY()

public:
	/** Settings for the Output Meters */
	UPROPERTY(EditAnywhere, config, Category = OutputMeter, meta = (ShowOnlyInnerProperties))
	FLoudnessMeterSettings OutputMeterSettings;

	/** Settings for the Output Meter dashboard tab (not visible to the user) */
	UPROPERTY(config)
	FOutputMeterDashboardSettings OutputMeterDashboardSettings;

	static FString GetAudioInsightsConfigFilename();
};

#undef UE_API
