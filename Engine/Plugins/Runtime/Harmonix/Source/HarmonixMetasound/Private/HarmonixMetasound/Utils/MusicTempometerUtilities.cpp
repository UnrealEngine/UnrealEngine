// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "HarmonixMetasound/Components/MusicClockComponent.h"
#include "HarmonixMetasound/Utils/MusicTempometerUtilities.h"
#include "HarmonixMidi/MidiSongPos.h"
#include "Materials/MaterialParameterCollectionInstance.h"
#include "Engine/World.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MusicTempometerUtilities)

TOptional<FMidiSongPos> MusicTempometerUtilities::UpdateMaterialParameterCollectionFromClock(const UMusicClockComponent* InClockComponent, const TOptional<FMidiSongPos>& InPreviousFrameMidiSongPos, const UMaterialParameterCollection* InMaterialParameterCollection, const FMusicTempometerMPCParameters& InMPCParameters, TWeakObjectPtr<UMaterialParameterCollectionInstance>& InOutMaterialParameterCollectionInstance)
{
	if (!InClockComponent)
	{
		return {};
	}

	TOptional<FMidiSongPos> MidiSongPos = InClockComponent->TryGetSongPos(ECalibratedMusicTimebase::VideoRenderTime);
	UpdateMaterialParameterCollectionFromSongPos(InClockComponent, MidiSongPos, InPreviousFrameMidiSongPos, InMaterialParameterCollection, InMPCParameters, InOutMaterialParameterCollectionInstance);
	return MidiSongPos;
}

void MusicTempometerUtilities::UpdateMaterialParameterCollectionFromSongPos(const UObject* InWorldContextObject, const TOptional<FMidiSongPos>& InCurrentFrameMidiSongPos, const TOptional<FMidiSongPos>& InPreviousFrameMidiSongPos, const UMaterialParameterCollection* InMaterialParameterCollection, const FMusicTempometerMPCParameters& InMPCParameters, TWeakObjectPtr<UMaterialParameterCollectionInstance>& InOutMaterialParameterCollectionInstance)
{
	// Find a MaterialParameterCollectionInstance to update.
	UMaterialParameterCollectionInstance* MaterialParameterCollectionInstance = InOutMaterialParameterCollectionInstance.Get();
	if (!MaterialParameterCollectionInstance)
	{
		if (InMPCParameters.IsValid() && InWorldContextObject)
		{
			if (UWorld* World = InWorldContextObject->GetWorld())
			{
				MaterialParameterCollectionInstance = World->GetParameterCollectionInstance(InMaterialParameterCollection);
				InOutMaterialParameterCollectionInstance = MaterialParameterCollectionInstance;
			}
		}

		if (!MaterialParameterCollectionInstance)
		{
			return;
		}
	}

	// Update the parameters for each frame. A frame with no position writes zeros and an invalid timestamp.
	TTuple<const TOptional<FMidiSongPos>*, const FMusicTempometerMPCParameterNames*> Frames[] = {
		{ &InCurrentFrameMidiSongPos, &InMPCParameters.CurrentFrameParameterNames },
		{ &InPreviousFrameMidiSongPos, &InMPCParameters.PreviousFrameParameterNames } };
	for (auto& Frame : Frames)
	{
		const TOptional<FMidiSongPos>& OptionalSongPos = *get<0>(Frame);
		const FMidiSongPos& MidiSongPos = OptionalSongPos.Get(FMidiSongPos::NoSongPos);
		const FMusicTempometerMPCParameterNames& MPCParameterNames = *get<1>(Frame);

		MaterialParameterCollectionInstance->SetScalarParameterValue(MPCParameterNames.SecondsIncludingCountInParameterName, MidiSongPos.SecondsIncludingCountIn);
		MaterialParameterCollectionInstance->SetScalarParameterValue(MPCParameterNames.BarsIncludingCountInParameterName, MidiSongPos.BarsIncludingCountIn);
		MaterialParameterCollectionInstance->SetScalarParameterValue(MPCParameterNames.BeatsIncludingCountInParameterName, MidiSongPos.BeatsIncludingCountIn);

		MaterialParameterCollectionInstance->SetScalarParameterValue(MPCParameterNames.SecondsFromBarOneParameterName, MidiSongPos.SecondsFromBarOne);
		MaterialParameterCollectionInstance->SetScalarParameterValue(MPCParameterNames.TimestampBarParameterName, float(MidiSongPos.Timestamp.Bar));
		MaterialParameterCollectionInstance->SetScalarParameterValue(MPCParameterNames.TimestampBeatInBarParameterName, MidiSongPos.Timestamp.Beat);

		MaterialParameterCollectionInstance->SetScalarParameterValue(MPCParameterNames.BarProgressParameterName, FMath::Fractional(MidiSongPos.BarsIncludingCountIn));
		MaterialParameterCollectionInstance->SetScalarParameterValue(MPCParameterNames.BeatProgressParameterName, FMath::Fractional(MidiSongPos.BeatsIncludingCountIn));

		MaterialParameterCollectionInstance->SetScalarParameterValue(MPCParameterNames.TimeSignatureNumeratorParameterName, MidiSongPos.TimeSignature.Numerator);
		MaterialParameterCollectionInstance->SetScalarParameterValue(MPCParameterNames.TimeSignatureDenominatorParameterName, MidiSongPos.TimeSignature.Denominator);
		MaterialParameterCollectionInstance->SetScalarParameterValue(MPCParameterNames.TempoParameterName, MidiSongPos.AuthoredTempo);
		MaterialParameterCollectionInstance->SetScalarParameterValue(MPCParameterNames.TimestampValidParameterName, OptionalSongPos.IsSet() ? 1.0f : 0.0f);
	}
}
