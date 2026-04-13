// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Engine/DeveloperSettings.h"
#include "LoudnessMeterSettings.h"
#include "Settings/CacheSettings.h"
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

	/** Settings for the Cache */
	UPROPERTY(EditAnywhere, config, Category = Cache, meta = (ShowOnlyInnerProperties))
	FCacheSettings CacheSettings;

	/** Settings for the Output Meter dashboard tab (not visible to the user) */
	UPROPERTY(config)
	FOutputMeterDashboardSettings OutputMeterDashboardSettings;

	static FString GetAudioInsightsConfigFilename();

#if WITH_EDITOR
	virtual void PostEditChangeChainProperty(struct FPropertyChangedChainEvent& PropertyChangedEvent) override;
#endif

	void SaveCacheSettings();

private:
	void SavePropertyToConfigFile(const FProperty* const PropertyToSave);
};

#undef UE_API
