// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "ModularSpec.h"
#include "SequencerAudioTrackSpec.generated.h"

class ULevelSequence;
class USoundBase;

/**
 * Editor spec for QMetry UE-TC-13225 (Sequencer - Audio Track - Basics): builds a temporary 30 fps Level Sequence
 * with a playback range of 0-750 and checks the Audio track editing steps on it, with the case's test sounds.
 */
UCLASS()
class USequencerAudioTrackSpec : public UModularSpec
{
	GENERATED_BODY()

public:
	//~ Begin UModularTest interface
	virtual void Define() override;
	virtual EMTFTestContext GetRequiredContext_Implementation() const override;
	virtual float GetPhaseTimeout_Implementation() const override;
	//~ End UModularTest interface

private:
	// The temporary Level Sequence each test edits; never saved.
	UPROPERTY(Transient)
	TObjectPtr<ULevelSequence> Sequence;

	// Channels_MSS, the MetaSound the case adds first.
	UPROPERTY(Transient)
	TObjectPtr<USoundBase> ChannelsMetaSound;

	// Channels_SoundWave, a one-shot sound wave 375 frames long at 30 fps.
	UPROPERTY(Transient)
	TObjectPtr<USoundBase> ChannelsSoundWave;

	// Channels_SoundCue, a Sound Cue that plays Channels_SoundWave.
	UPROPERTY(Transient)
	TObjectPtr<USoundBase> ChannelsSoundCue;
};
