// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "ActiveSound.h"
#include "IAudioModulation.h"

namespace AudioModulationInheritance
{
	float MixInRoutedValue(const Audio::FModulationParameter& InParam, float InValueA, float InValueB);

	TArray<TSet<TObjectPtr<USoundModulatorBase>>> GetEffectiveVolumeModulatorsFromActiveSound(const FActiveSound& InActiveSound);

	TSet<TObjectPtr<USoundModulatorBase>> GetEffectiveVolumeModulatorsFromWaveInstance(const FWaveInstance& InWaveInstance, const FActiveSound& InActiveSound);

}

