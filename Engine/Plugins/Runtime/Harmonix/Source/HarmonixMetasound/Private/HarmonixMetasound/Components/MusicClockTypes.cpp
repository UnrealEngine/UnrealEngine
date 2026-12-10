// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "HarmonixMetasound/Components/MusicClockTypes.h"
#include "HarmonixMetasound/MusicSource/MusicSourceSettings.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MusicClockTypes)

TScriptInterface<IMusicSource> FWallClockMusicClockSettings::CreateSource(UObject* WorldContextObj) const
{
	if (TempoMap)
	{
		FMidiMusicSourceSettings SourceSettings;
		SourceSettings.MidiFile = TempoMap;
		SourceSettings.StartPositionSeconds = StartPositionSecs;
		return SourceSettings.CreateSource(WorldContextObj);
	}

	FManualMusicSourceSettings SourceSettings;
	SourceSettings.Tempo = DefaultTempo;
	SourceSettings.TimeSigNumerator = DefaultTimeSigNumerator;
	SourceSettings.TimeSigDenominator = DefaultTimeSigDenominator;
	SourceSettings.StartPositionSeconds = StartPositionSecs;
	return SourceSettings.CreateSource(WorldContextObj);
}

TScriptInterface<IMusicSource> FMetasoundMusicClockSettings::CreateSource(UObject* WorldContextObj) const
{
	FMetasoundMusicSourceSettings SourceSettings;
	SourceSettings.AudioComponent = AudioComponent;
	SourceSettings.OutputPinName = MetasoundOutputName;
	return SourceSettings.CreateSource(WorldContextObj);
}
