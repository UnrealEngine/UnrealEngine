// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Engine/DeveloperSettings.h"
#include "LoudnessMeterSettings.h"

#include "AudioInsightsSettings.generated.h"

#define UE_API AUDIOINSIGHTS_API

UCLASS(MinimalAPI, config = AudioInsights)
class UAudioInsightsSettings : public UDeveloperSettings
{
	GENERATED_BODY()

public:
	/** Settings for the Output Meter dashboard tab */
	UPROPERTY(EditAnywhere, config, Category = OutputMeter, meta = (ShowOnlyInnerProperties))
	FLoudnessMeterSettings OutputMeterSettings;
};

#undef UE_API
