// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Engine/DeveloperSettings.h"
#include "TweenSettings.generated.h"

/** Project-user settings exposing the tunable constants used by the tween tools. */
UCLASS(config=EditorPerProjectUserSettings, MinimalAPI, meta=(DisplayName="Tweens Properties"))
class UTweenSettings : public UDeveloperSettings
{
	GENERATED_BODY()

public:

	/** Maximum value offset applied by the Blend To Noise tool (at full slider). */
	UPROPERTY(config, EditAnywhere, Category="Blend To Noise")
	double NoiseAmplitude = 10.0;

	/** Noise input units per frame; lower = smoother across frames. */
	UPROPERTY(config, EditAnywhere, Category="Blend To Noise")
	double NoiseFrequency = 0.25;

	/** Maximum value offset applied by the Blend To Wave tool (at full slider). */
	UPROPERTY(config, EditAnywhere, Category="Blend To Wave")
	double WaveAmplitude = 10.0;

	/** One full sine cycle per this many seconds. */
	UPROPERTY(config, EditAnywhere, Category="Blend To Wave")
	double WavePeriodSeconds = 0.25;

	/** Phase offset added to the wave, in radians. */
	UPROPERTY(config, EditAnywhere, Category="Blend To Wave")
	double WaveFrequencyOffset = 0.0;
};
