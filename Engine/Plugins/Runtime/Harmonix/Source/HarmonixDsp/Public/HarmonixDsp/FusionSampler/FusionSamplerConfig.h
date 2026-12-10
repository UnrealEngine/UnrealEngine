// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Harmonix/HarmonixDeveloperSettings.h"
#include "HarmonixDsp/FusionSampler/FusionVoicePool.h"

#include "FusionSamplerConfig.generated.h"

#define UE_API HARMONIXDSP_API

UCLASS(MinimalAPI, Config = Engine, defaultconfig, meta = (DisplayName = "Fusion Sampler Settings"))
class UFusionSamplerConfig : public UHarmonixDeveloperSettings
{
	GENERATED_BODY()

public:

	UPROPERTY(config, EditDefaultsOnly, Category = "Voice Pools")
	FFusionVoiceConfig DefaultVoicePoolConfig;

	UPROPERTY(config, EditDefaultsOnly, Category = "Voice Pools")
	TMap<FName, FFusionVoiceConfig> VoicePoolConfigs;

	/** Loudness compensation for formant-preserving pitch shifting. Shared by all voice pools. */
	UPROPERTY(config, EditDefaultsOnly, Category = "Pitch Shifter")
	FFusionFormantVolumeCorrection FormantVolumeCorrection;

	UE_API FFusionVoiceConfig GetVoiceConfigForPoolName(FName PoolName) const;

#if WITH_EDITOR
	UE_API virtual void PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent) override;
#endif
};

#undef UE_API
