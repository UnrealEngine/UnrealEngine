// Copyright Epic Games, Inc. All Rights Reserved.
#include "ActiveSound.h"
#include "IAudioModulation.h"

namespace AudioModulationInheritance
{
	float MixInRoutedValue(const Audio::FModulationParameter& InParam, float InValueA, float InValueB);

	TSet<TObjectPtr<USoundModulatorBase>> GetEffectiveVolumeModulators(const FActiveSound& InActiveSound);
}

