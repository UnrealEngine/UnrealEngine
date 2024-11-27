// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "FrameBasedMusicMap.h"
#include "MovieSceneClock.h"
#include "MovieSceneMusicalClock.generated.h"

class UFrameBasedMusicMap;

UCLASS(MinimalAPI)
class UMovieSceneMusicalClock : public UMovieSceneClock
{
public:

	GENERATED_BODY()

	virtual TSharedPtr<FMovieSceneTimeController> MakeTimeController(UObject* PlaybackContext) const override;
	virtual void HandleTickResolutionChange(FFrameRate PreviousTickResolution, FFrameRate NewTickResolution) override;
	virtual bool MakeSubSequenceTransform(const FMovieSceneSectionTimingParametersFrames& Timing, const UMovieSceneSubSection* SubSection, FMovieSceneSequenceTransform& OutTransform) const;

	UPROPERTY()
	TObjectPtr<UFrameBasedMusicMap> MusicMap;

	UPROPERTY()
	FSoftObjectPath ClockComponentPath;

	UPROPERTY()
	EUpdateClockSource FallbackClock = EUpdateClockSource::Audio;

	UPROPERTY()
	bool bDisplayFramesAsBarsBeats = true;

	void MUSICALMODE_API CreateSimpleMusicMap(float InBpm, const FFrameBasedTimeSignature& InTimeSignature);
	
	void SetAuditionTempo(float InAuditionTempo) { AuditionTempo = InAuditionTempo; }

	float GetAuditionTempo() const { return AuditionTempo < 1.0f ? MusicMap->GetInitialTempo() : AuditionTempo; }

private:
	UPROPERTY()
	float AuditionTempo = 0.0f; // if < 1.0 then audition at music map's initial tempo. 	
};

