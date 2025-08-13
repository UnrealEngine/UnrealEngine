// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "FrameHitchData.h"
#include "TimecodeHitchChannels.h"
#include "UObject/Object.h"
#include "FrameHitchSceneDecoration.generated.h"

/**
 * This decoration contain stores a target and actual FTimecode for each frame for the purposes of detecting whether the engine was running behind,
 * i.e. was hitching, on a previous frame during take recording.
 *
 * This data can be used to visualize hitches in the Sequencer UI.
 */
UCLASS()
class UFrameHitchSceneDecoration : public UObject
{
	GENERATED_BODY()
public:

	/** Target timecode that the frame was supposed to have */
	UPROPERTY()
	FTakeMovieSceneHitchTimecodeCurves TargetTimecode;
	/** Actual timecode that was recorded */
	UPROPERTY()
	FTakeMovieSceneHitchTimecodeCurves ActualTimecode;

	/** The frame rate at which was recorded. Determines the number of frames per second in the FTimecode. */
	UPROPERTY()
	FFrameRate FrameRate;

	/** Evaluates the curve data at the specified time. */
	TAKEMOVIESCENE_API TOptional<UE::TakeMovieScene::FFrameHitchData> Evaluate(const FFrameTime& InFrameTime) const;
};
