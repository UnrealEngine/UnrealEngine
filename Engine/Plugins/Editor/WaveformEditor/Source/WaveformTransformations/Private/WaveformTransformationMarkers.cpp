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

	//Prevent USoundWave from overwriting the Transformation unintentionally
	if(Markers->WaveCues.IsEmpty())
	{
		Markers->WaveCues = InOutConfiguration.WaveCues;
	}
}

void UWaveformTransformationMarkers::OverwriteTransformation()
{
	Markers->WaveCues.Empty();
}

#if WITH_EDITOR
void UWaveCueArray::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);

	const FName PropertyName = PropertyChangedEvent.GetPropertyName();
	if (PropertyName == GET_MEMBER_NAME_CHECKED(UWaveCueArray, WaveCues) &&
		PropertyChangedEvent.ChangeType == EPropertyChangeType::ArrayAdd)
	{
		check(WaveCues.Num() > 0);

		int32 LargestCuePointID = 0;
		for (int32 Index = WaveCues.Num()-1; Index >= 0; Index--)
		{
			if (WaveCues[Index].CuePointID > LargestCuePointID)
			{
				LargestCuePointID = WaveCues[Index].CuePointID + 1;
			}
		}
		//Elements can be inserted at any index in the array
		for (FSoundWaveCuePoint& CuePoint : WaveCues)
		{
			if (CuePoint.CuePointID == INDEX_NONE)
			{
				CuePoint.CuePointID = LargestCuePointID++;
			}
		}
	}
}
#endif