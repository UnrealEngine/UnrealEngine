// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MusicTypes/MusicalAsset.h"
#include "MusicTypes/MusicHandle.h"
#include "MusicEnvironmentClockSource.h"
#include "UObject/Interface.h"
#include "HarmonixMusicHandle.generated.h"

class UAudioComponent;
class UHarmonixMusicAsset;
class UMusicClockComponent;
class USoundBase;

/**
 * UHarmonixMusicHandle
 * 
 * This defines a concrete implementation of the IMusicHandle interface. It is a wrapper around
 * a UAudioComponent and a UMusicClockComponent. Using those two components this class can
 * control the transport of the playing music (play, pause, continue, seek stop, kill) and
 * provide the holder with a source of musical time.
 *
 * This is the 'flavor' of IMusicHandle returned by the UHarmonixMetasoundMusicAsset class (among others
 * in the future) when it is asked to instantiate itself (play).
 */

UCLASS()
class HARMONIXMETASOUND_API UHarmonixMusicHandle : public UObject, public IMusicHandle
{
public:
	GENERATED_BODY()
public:
	static UHarmonixMusicHandle* Instantiate(UHarmonixMusicAsset* Asset, UObject* PlaybackContext, UAudioComponent* OnComponent, float FromSeconds = 0.0f, bool bIsAudition = false);

	virtual bool IsValid() const override;
	virtual void Tick(float DeltaSeconds) override;

	//** Transport
	virtual bool Play(float FromSeconds = 0.0f) override;
	virtual void Pause() override;
	virtual void Continue() override;
protected:
	virtual void Stop_Internal() override;
	virtual void Kill_Internal() override;
public:

	virtual bool IsUsingAsset(const UObject* Asset) const override;

	virtual TScriptInterface<IMusicEnvironmentClockSource> GetMusicClockSource() override;

private:
	UPROPERTY(Transient)
	TObjectPtr<UAudioComponent> AudioComponent;

	UPROPERTY(Transient)
	TObjectPtr<UMusicClockComponent> MusicClockComponent;

	UPROPERTY(Transient)
	TObjectPtr<UHarmonixMusicAsset> PlayingAsset;

	bool bHasStarted = false;
};
