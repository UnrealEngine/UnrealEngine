// Copyright Epic Games, Inc. All Rights Reserved.

#include "WaveformTransformationMarkers.h"
#include "Sound/SoundWave.h"

DEFINE_LOG_CATEGORY(LogWaveformTransformationMarkers);

FWaveTransformationMarkers::FWaveTransformationMarkers(double InStartLoopTime, double InEndLoopTime)
: StartLoopTime(InStartLoopTime)
, EndLoopTime(InEndLoopTime){}

void FWaveTransformationMarkers::ProcessAudio(Audio::FWaveformTransformationWaveInfo& InOutWaveInfo) const
{
	check(InOutWaveInfo.SampleRate > 0.f && InOutWaveInfo.Audio != nullptr);

	Audio::FAlignedFloatBuffer& InputAudio = *InOutWaveInfo.Audio;

	if (InputAudio.Num() == 0)
	{
		return;
	}

	check(StartLoopTime >= 0);
	check(InOutWaveInfo.NumChannels > 0);

	const int64 StartSampleOffset = InOutWaveInfo.StartFrameOffset;

	int64 StartSample = FMath::RoundToInt32(StartLoopTime * InOutWaveInfo.SampleRate) * InOutWaveInfo.NumChannels;
	StartSample = FMath::Max(0, StartSample - StartSampleOffset);

	if (StartSample > InputAudio.Num())
	{
		return;
	}
	
	int64 EndSample = InputAudio.Num() - 1;

	if (EndLoopTime > 0.f)
	{
		const int64 EndFrame = FMath::RoundToInt32(EndLoopTime * InOutWaveInfo.SampleRate) * InOutWaveInfo.NumChannels;
		EndSample = FMath::Max(StartSample + 1, EndFrame - 1 - StartSampleOffset);

		// EndLoopTime can be beyond the length of the file if there is a Trim
		if (EndSample > InputAudio.Num() - 1)
		{
			EndSample = InputAudio.Num() - 1;
			UE_LOG(LogWaveformTransformationMarkers, Warning, TEXT("Cutting a loop point with a trim!"));
		}

		EndSample = FMath::Min(EndSample, InputAudio.Num() - 1);
	}

	const int32 FinalSize = EndSample - StartSample + 1;

	if (FinalSize <= 2)
	{
		UE_LOG(LogWaveformTransformationMarkers, Warning, TEXT("Previewing loop of sample size 1!"));
		
		return;
	}

	InOutWaveInfo.StartFrameOffset = StartSample - (StartSample % InOutWaveInfo.NumChannels);
	InOutWaveInfo.NumEditedSamples = FinalSize;

	// Audio needs no trimming
	if (FinalSize == InputAudio.Num())
	{
		return;
	}

	// Apply trim to the audio to audition the desired loop region
	TArray<float> TempBuffer;
	TempBuffer.AddUninitialized(FinalSize);

	FMemory::Memcpy(TempBuffer.GetData(), &InputAudio[StartSample], FinalSize * sizeof(float));

	InputAudio.Empty();
	InputAudio.AddUninitialized(FinalSize);

	FMemory::Memcpy(InputAudio.GetData(), TempBuffer.GetData(), FinalSize * sizeof(float));
}

UWaveformTransformationMarkers::UWaveformTransformationMarkers(const FObjectInitializer& ObjectInitializer) : Super(ObjectInitializer)
{
	if(Markers == nullptr)
	{
		Markers = ObjectInitializer.CreateDefaultSubobject<UWaveCueArray>(this, TEXT("Markers"));
	}
}

Audio::FTransformationPtr UWaveformTransformationMarkers::CreateTransformation() const
{
	return MakeUnique<FWaveTransformationMarkers>(StartLoopTime, EndLoopTime);
}

void UWaveformTransformationMarkers::UpdateConfiguration(FWaveTransformUObjectConfiguration& InOutConfiguration)
{
	check(Markers != nullptr);
	Markers->InitMarkersIfNotSet(InOutConfiguration.WaveCues);

	if (!bCachedIsPreviewingLoopRegion)
	{
		bCachedSoundWaveLoopState = InOutConfiguration.bCachedSoundWaveLoopState;
		EndLoopTime = -1;
	}
	else
	{
		InOutConfiguration.StartTime = StartLoopTime;
	}

	// Update after setting bCachedSoundWaveLoopState so bCachedSoundWaveLoopState isn't overwritten
	bCachedIsPreviewingLoopRegion = bIsPreviewingLoopRegion;

	InOutConfiguration.bIsPreviewingLoopRegion = bIsPreviewingLoopRegion;
	InOutConfiguration.bCachedSoundWaveLoopState = bCachedSoundWaveLoopState;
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
		InOutSoundWave.SetSoundWaveCuePoints(Markers->CuesAndLoops);
	}
	// Handles the case if there are multiple marker transformations to preserve all marker "tracks"
	else
	{
		TArray<FSoundWaveCuePoint> SoundWaveCuePoints(InOutSoundWave.GetSoundWaveCuePoints());
		SoundWaveCuePoints.Append(Markers->CuesAndLoops);
		
		InOutSoundWave.SetSoundWaveCuePoints(SoundWaveCuePoints);
	}
}

void UWaveformTransformationMarkers::GetTransformationInfo(FWaveformTransformationInfo& InOutTransformationInfo) const
{
	check(Markers != nullptr);
	InOutTransformationInfo.AllCuePoints.Append(Markers->CuesAndLoops);
}

void UWaveCueArray::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);

	for (FSoundWaveCuePoint& CuePoint : CuesAndLoops)
	{
		if (CuePoint.IsLoopRegion() && CuePoint.FrameLength < MinLoopSize)
		{
			CuePoint.FrameLength = MinLoopSize;
		}
	}

	const FName PropertyName = PropertyChangedEvent.GetPropertyName();
	if (PropertyName == GET_MEMBER_NAME_CHECKED(UWaveCueArray, CuesAndLoops) && CuesAndLoops.Num() > 0)
	{
		int32 LargestCuePointID = 1;

		for (int32 Index = CuesAndLoops.Num() - 1; Index >= 0; Index--)
		{
			if (CuesAndLoops[Index].CuePointID >= LargestCuePointID)
			{
				LargestCuePointID = CuesAndLoops[Index].CuePointID + 1;
			}
		}

		// When an element is added or reset to default, CuePointID is equal to INDEX_NONE so only those cue points have to be addressed
		if (PropertyChangedEvent.ChangeType & (EPropertyChangeType::ArrayAdd | EPropertyChangeType::ResetToDefault |
				EPropertyChangeType::Unspecified | EPropertyChangeType::Redirected))
		{
			// Elements can be inserted at any index in the array
			for (FSoundWaveCuePoint& CuePoint : CuesAndLoops)
			{
				if (CuePoint.CuePointID == INDEX_NONE)
				{
					CuePoint.CuePointID = LargestCuePointID++;
				}
			}
		}
		// When an element is duplicated, the CuePointID is also duplicated so the new cue point needs a new unique ID
		// Only works for adjacent indicies which is sufficient for the way Duplicate works in the details panel
		else if (PropertyChangedEvent.ChangeType & EPropertyChangeType::Duplicate)
		{
			int32 PrevCuePointID = INDEX_NONE;

			for (FSoundWaveCuePoint& CuePoint : CuesAndLoops)
			{
				if (CuePoint.CuePointID == PrevCuePointID)
				{
					CuePoint.CuePointID = LargestCuePointID++;
				}

				PrevCuePointID = CuePoint.CuePointID;
			}
		}
	}
}

void UWaveCueArray::InitMarkersIfNotSet(const TArray<FSoundWaveCuePoint>& InMarkers)
{
	//Prevent USoundWave from overwriting the Transformation unintentionally
	if (!bIsInitialized)
	{
		CuesAndLoops = InMarkers;
		bIsInitialized = true;
	}
}

void UWaveCueArray::Reset()
{
	CuesAndLoops.Empty();
	bIsInitialized = false;
}
#endif

void UWaveCueArray::EnableLoopRegion(FSoundWaveCuePoint* OutSoundWaveCue)
{
	check(OutSoundWaveCue != nullptr);
	OutSoundWaveCue->SetLoopRegion(true);
}
