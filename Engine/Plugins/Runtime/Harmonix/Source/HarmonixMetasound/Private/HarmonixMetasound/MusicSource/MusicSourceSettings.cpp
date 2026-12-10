// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "HarmonixMetasound/MusicSource/MusicSourceSettings.h"
#include "HarmonixMetasound/MusicSource/MetasoundMusicSource.h"
#include "HarmonixMetasound/MusicSource/RuntimeMusicSource.h"
#include "HarmonixMetasound/MusicClock/WorldTimeSourceController.h"
#include "HarmonixMetasound/Subsystems/MidiClockUpdateSubsystem.h"
#include "Components/AudioComponent.h"
#include "HarmonixMidi/MidiFile.h"

TScriptInterface<IMusicSource> FMusicSourceSettings::CreateSource(UObject* Outer) const
{
	checkNoEntry(); // Base class — subclasses must override. Stripped in shipping.
	UE_LOGF(LogTemp, Warning, "FMusicSourceSettings::CreateSource called on base type. Use a concrete settings subclass.");
	return {};
}

TScriptInterface<IMusicSource> FMetasoundMusicSourceSettings::CreateSource(UObject* Outer) const
{
	if (!::IsValid(AudioComponent))
	{
		return {};
	}

	UMetasoundMusicSource* Source = NewObject<UMetasoundMusicSource>(Outer);
	Source->ConnectToAudioComponent(AudioComponent, OutputPinName);
	UMidiClockUpdateSubsystem::TrackMusicSource(Source);
	return TScriptInterface<IMusicSource>(Source);
}

TScriptInterface<IMusicSource> FMidiMusicSourceSettings::CreateSource(UObject* Outer) const
{
	if (!MidiFile)
	{
		return {};
	}

	TSharedPtr<Harmonix::FWorldTimeSourceController> TimeSource = MakeShared<Harmonix::FWorldTimeSourceController>(Outer);
	URuntimeMusicSource* Source = NewObject<URuntimeMusicSource>(Outer);
	Source->InitializeWithMidi(TimeSource, MidiFile);
	Source->SetStartPositionSeconds(StartPositionSeconds);
	UMidiClockUpdateSubsystem::TrackMusicSource(Source);
	return TScriptInterface<IMusicSource>(Source);
}

TScriptInterface<IMusicSource> FManualMusicSourceSettings::CreateSource(UObject* Outer) const
{
	TSharedPtr<Harmonix::FWorldTimeSourceController> TimeSource = MakeShared<Harmonix::FWorldTimeSourceController>(Outer);
	URuntimeMusicSource* Source = NewObject<URuntimeMusicSource>(Outer);
	Source->Initialize(TimeSource, nullptr);
	Source->SetTempo(Tempo);
	Source->SetTimeSignature(TimeSigNumerator, TimeSigDenominator);
	Source->SetStartPositionSeconds(StartPositionSeconds);
	UMidiClockUpdateSubsystem::TrackMusicSource(Source);
	return TScriptInterface<IMusicSource>(Source);
}
