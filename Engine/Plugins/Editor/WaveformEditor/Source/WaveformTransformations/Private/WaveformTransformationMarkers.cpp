// Copyright Epic Games, Inc. All Rights Reserved.

#include "WaveformTransformationMarkers.h"
#include "Sound/SoundWave.h"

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
	Markers->InitMarkersIfNotSet(InOutConfiguration.WaveCues);
}

void UWaveformTransformationMarkers::OverwriteTransformation()
{
	check(Markers != nullptr);
	Markers->Reset();
}

void UWaveformTransformationMarkers::ModifyMarkerLoopRegion(ELoopModificationControls Modification) const
{
	check(Markers != nullptr);
	Markers->ModifyMarkerLoop.ExecuteIfBound(Modification);
}

void UWaveformTransformationMarkers::CycleMarkerLoopRegion(ELoopModificationControls Modification) const
{
	check(Markers != nullptr);
	Markers->CycleMarkerLoop.ExecuteIfBound(Modification);
}

#if WITH_EDITOR
void UWaveformTransformationMarkers::OverwriteSoundWaveData(USoundWave& InOutSoundWave)
{
	uint32 TransformationMarkerCount = 0;
	uint32 ThisTransformationNumber = 0;

	for (TObjectPtr<UWaveformTransformationBase> Transformation : InOutSoundWave.Transformations)
	{
		TObjectPtr<UWaveformTransformationMarkers> MarkersTransformation = Cast<UWaveformTransformationMarkers>(Transformation);
		if (MarkersTransformation)
		{
			TransformationMarkerCount++;
			if (this == MarkersTransformation)
			{
				ThisTransformationNumber = TransformationMarkerCount;
				break;
			}
		}
	}

	check(ThisTransformationNumber > 0);

	// If this is the first Marker transformation, overwrite the soundwave original SoundWaveCuePoints
	if (ThisTransformationNumber == 1)
	{
		InOutSoundWave.SetSoundWaveCuePoints(Markers->WaveCues);
	}
	// Handles the case if there are multiple marker transformations to preserve all marker "tracks"
	else
	{
		TArray<FSoundWaveCuePoint> SoundWaveCuePoints(InOutSoundWave.GetSoundWaveCuePoints());
		SoundWaveCuePoints.Append(Markers->WaveCues);
		
		InOutSoundWave.SetSoundWaveCuePoints(SoundWaveCuePoints);
	}
}

void UWaveformTransformationMarkers::GetTransformationInfo(FWaveformTransformationInfo& InOutTransformationInfo) const
{
	check(Markers != nullptr);
	InOutTransformationInfo.AllCuePoints.Append(Markers->WaveCues);
}

void UWaveCueArray::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);

	const FName PropertyName = PropertyChangedEvent.GetPropertyName();
	if (PropertyName == GET_MEMBER_NAME_CHECKED(UWaveCueArray, WaveCues) &&
		(PropertyChangedEvent.ChangeType & (EPropertyChangeType::ArrayAdd | EPropertyChangeType::ResetToDefault | 
			EPropertyChangeType::Unspecified | EPropertyChangeType::Redirected)))
	{
		check(WaveCues.Num() > 0);

		int32 LargestCuePointID = 1;
		for (int32 Index = WaveCues.Num()-1; Index >= 0; Index--)
		{
			if (WaveCues[Index].CuePointID >= LargestCuePointID)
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

void UWaveCueArray::InitMarkersIfNotSet(const TArray<FSoundWaveCuePoint>& InMarkers)
{
	//Prevent USoundWave from overwriting the Transformation unintentionally
	if (!bIsInitialized)
	{
		WaveCues = InMarkers;
		bIsInitialized = true;
	}
}

void UWaveCueArray::Reset()
{
	WaveCues.Empty();
	bIsInitialized = false;
}
#endif

void UWaveCueArray::EnableLoopRegion(FSoundWaveCuePoint* OutSoundWaveCue)
{
	check(OutSoundWaveCue != nullptr);
	OutSoundWaveCue->SetLoopRegion(true);
}
