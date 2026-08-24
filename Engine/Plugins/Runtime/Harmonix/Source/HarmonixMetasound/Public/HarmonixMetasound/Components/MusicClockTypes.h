// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Harmonix/MusicalTimebase.h"
#include "UObject/NameTypes.h"
#include "UObject/ScriptInterface.h"

#include "MusicClockTypes.generated.h"

class UAudioComponent;
class UMidiFile;
class FMusicClockDriverBase;
class IMusicSource;

USTRUCT(MinimalAPI)
struct FMusicClockSettingsBase
{
	GENERATED_BODY()

	UPROPERTY()
	float DefaultTempo = 120.f;

	UPROPERTY()
	int32 DefaultTimeSigNumerator = 4;

	UPROPERTY()
	int32 DefaultTimeSigDenominator = 4;

	/**
	 * Which calibrated timebase the source created by CreateSource already produces.
	 */
	UPROPERTY()
	ECalibratedMusicTimebase SourceStreamTimebase = ECalibratedMusicTimebase::AudioRenderTime;

	virtual TSharedPtr<FMusicClockDriverBase> MakeInstance(UObject* WorldContextObj) const
	{
		unimplemented();
		return nullptr;
	}

	/**
	 * Create the IMusicSource equivalent of these settings, for the music source backend.
	 */
	virtual TScriptInterface<IMusicSource> CreateSource(UObject* WorldContextObj) const
	{
		return {};
	}

	virtual ~FMusicClockSettingsBase() = default;
};

USTRUCT(DisplayName = "Wall Clock")
struct FWallClockMusicClockSettings final : public FMusicClockSettingsBase
{
	GENERATED_BODY()

	FWallClockMusicClockSettings()
	{
		// A wall clock runs alongside playback, so its stream is what the player hears rather than
		// where the audio renderer is.
		SourceStreamTimebase = ECalibratedMusicTimebase::ExperiencedTime;
	}

	UPROPERTY(EditAnywhere, Category = "MusicClock")
	TObjectPtr<UMidiFile> TempoMap;

	UPROPERTY(EditAnywhere, Category = "MusicClock")
	float StartPositionSecs = 0.0f;

	virtual TSharedPtr<FMusicClockDriverBase> MakeInstance(UObject* WorldContextObj) const override;
	virtual TScriptInterface<IMusicSource> CreateSource(UObject* WorldContextObj) const override;
};

USTRUCT(DisplayName = "MetaSound Clock")
struct FMetasoundMusicClockSettings final : public FMusicClockSettingsBase
{
	GENERATED_BODY()
	
	UPROPERTY(EditAnywhere, Category = "MusicClock")
	FName MetasoundOutputName = "MIDI Clock";

	UPROPERTY(VisibleAnywhere, Category = "MusicClock")
	TObjectPtr<UAudioComponent> AudioComponent;

	virtual TSharedPtr<FMusicClockDriverBase> MakeInstance(UObject* WorldContextObj) const override;
	virtual TScriptInterface<IMusicSource> CreateSource(UObject* WorldContextObj) const override;
};
