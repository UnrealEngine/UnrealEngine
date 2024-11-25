// Copyright Epic Games, Inc. All Rights Reserved.

#include "WaveformTransformationMarkers.h"

UWaveformTransformationMarkers::UWaveformTransformationMarkers(const FObjectInitializer& ObjectInitializer) : Super(ObjectInitializer)
{
	if(Markers == nullptr)
	{
		Markers = ObjectInitializer.CreateDefaultSubobject<UWaveCueArray>(this, TEXT("Markers"));
	}
}

Audio::FTransformationPtr UWaveformTransformationMarkers::CreateTransformation() const
{
	return MakeUnique<FWaveTransformationMarkers>();
}

void UWaveformTransformationMarkers::UpdateConfiguration(FWaveTransformUObjectConfiguration& InOutConfiguration)
{
	check(Markers != nullptr);
	
	Markers->WaveCues.Empty();
	for (const FWaveCue& WaveCue : InOutConfiguration.WaveCues)
	{
		Markers->WaveCues.Emplace(WaveCue);
	}
}