// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once
#include "MusicTypes/MusicalAsset.h"
#include "MusicTypes/MusicHandle.h"
#include "HarmonixMusicAsset.h"

#include "HarmonixWaveMusicAsset.generated.h"

/**
 * This file defines a UHarmonixMetasoundMusicAsset, an implementation of the UHarmonixMusicAsset
 * class. 
 * 
 * In this case, the music asset is comprised of a MetaSound that uses the Harmonix MetaSound nodes to 
 * generate musical time, and a midi file which maps the tempo and time signatures that define the music's
 * form. 
 */

class USoundWave;
class UMidiFile;

UCLASS(BlueprintType, Category = "Music", Meta = (DisplayName = "Harmonix Wave Music"))
class HARMONIXMETASOUND_API UHarmonixWaveMusicAsset : public UHarmonixMusicAsset
{
GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, Category = "Music")
	TObjectPtr<USoundWave> WaveFile;

#if WITH_EDITOR
	virtual void PostEditChangeProperty(struct FPropertyChangedEvent& PropertyChangedEvent) override;
#endif

protected:
	virtual UMetaSoundSource* GetMetaSoundSource();

private:
	UPROPERTY(Transient)
	TObjectPtr<UMetaSoundSource> CachedMetasound;
};

