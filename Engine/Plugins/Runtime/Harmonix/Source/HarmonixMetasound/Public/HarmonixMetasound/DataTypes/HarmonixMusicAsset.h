// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once
#include "MusicTypes/MusicalAsset.h"
#include "MusicTypes/MusicHandle.h"

#include "HarmonixMusicAsset.generated.h"

/**
 * This file defines a UHarmonixMusicAsset, an implementation of the pure virtual IMusicalAsset 
 * interface that will act as a base class for UHarmonixMetasoundMusicAsset and UHarmonixWaveMusicAsset.
 * 
 * As such, it can return an FMusicHandle when it is asked to PrepareToPlay or Play.
 */

class UMetaSoundSource;
class UMidiFile;

/**
 * UHarmonixMusicAsset
 * An implementation of the pure virtual IMusicalAsset interface that will act as a base class
 * for UHarmonixMetasoundMusicAsset and UHarmonixWaveMusicAsset. As such, it can return an
 * FMusicHandle when it is asked to PrepareToPlay or Play.
 */
UCLASS(BlueprintType, Category = "Music", Meta = (DisplayName = "Harmonix MetaSound Music"))
class HARMONIXMETASOUND_API UHarmonixMusicAsset : public UObject, public IMusicalAsset
{
GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, Category = "Music")
	TObjectPtr<UMidiFile> MidiSongMap;

	virtual UMetaSoundSource* GetMetaSoundSource() { return nullptr; }

	//** BEGIN IMusicalAsset
public:
	virtual void CreateFrameBasedMusicMap(UFrameBasedMusicMap* Map) const override;
	virtual FMarkerProviderResults GatherMarkers(const UFrameBasedMusicMap* Map) const override;
protected:
	virtual FMusicHandle PrepareToPlay_Internal(UObject* PlaybackContext, UAudioComponent* OnComponennt = nullptr, float FromSeconds = 0.0f, bool IsAudition = false) override;
	virtual FMusicHandle Play_Internal(UObject* PlaybackContext, UAudioComponent* OnComponennt = nullptr, float FromSeconds = 0.0f, bool IsAudition = false) override;
	//** END IMusicalAsset
};	