// Copyright Epic Games, Inc. All Rights Reserved.

#include "HarmonixMetasound/Components/MusicClockTypes.h"
#include "HarmonixMetasound/Components/WallClockMusicClockDriver.h"
#include "HarmonixMetasound/Components/MetasoundMusicClockDriver.h"
#include "HarmonixMetasound/MusicSource/MusicSourceSettings.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MusicClockTypes)

TSharedPtr<FMusicClockDriverBase> FWallClockMusicClockSettings::MakeInstance(UObject* WorldContextObj) const
{
	return MakeShared<FWallClockMusicClockDriver>(WorldContextObj, *this);
}

TScriptInterface<IMusicSource> FWallClockMusicClockSettings::CreateSource(UObject* WorldContextObj) const
{
	if (TempoMap)
	{
		FMidiMusicSourceSettings SourceSettings;
		SourceSettings.MidiFile = TempoMap;
		SourceSettings.StartPositionSeconds = StartPositionSecs;
		return SourceSettings.CreateSource(WorldContextObj);
	}

	// Without a tempo map the defaults describe the whole song, the same way
	// FMusicClockDriverBase::ResetDefaultSongMaps builds the legacy driver's default maps.
	FManualMusicSourceSettings SourceSettings;
	SourceSettings.Tempo = DefaultTempo;
	SourceSettings.TimeSigNumerator = DefaultTimeSigNumerator;
	SourceSettings.TimeSigDenominator = DefaultTimeSigDenominator;
	SourceSettings.StartPositionSeconds = StartPositionSecs;
	return SourceSettings.CreateSource(WorldContextObj);
}

TSharedPtr<FMusicClockDriverBase> FMetasoundMusicClockSettings::MakeInstance(UObject* WorldContextObj) const
{
	return MakeShared<FMetasoundMusicClockDriver>(WorldContextObj, *this);
}

TScriptInterface<IMusicSource> FMetasoundMusicClockSettings::CreateSource(UObject* WorldContextObj) const
{
	// The source settings return nothing without a valid audio component, which drops the component
	// back to the legacy driver.
	FMetasoundMusicSourceSettings SourceSettings;
	SourceSettings.AudioComponent = AudioComponent;
	SourceSettings.OutputPinName = MetasoundOutputName;
	return SourceSettings.CreateSource(WorldContextObj);
}
