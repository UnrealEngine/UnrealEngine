// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "TakeRecorderTimeProcessing.h"
#include "Misc/NotNull.h"
#include "Misc/QualifiedFrameTime.h"
#include "Templates/UnrealTemplate.h"
#include "UObject/WeakObjectPtrTemplates.h"

class UTimecodeProvider;
class UTakeRecorder;

namespace UE::TakeRecorder
{
/**
 * Records target and actual per-frame timecode and attached the data as UFrameHitchSceneDecoration to the root UMovieScene.
 * Target timecode: Holds the unestimated timecode of the UTimecodeProvider underlying UTimecodeRegressionProvider.
 * Actual timecode: Holds the timecode of FApp::CurrentFrameTime, which would usually (if the engine is set up) be what UTimecodeRegressionProvider
 * estimates.
 */
class FFrameHitchDecorationRecorder : public FNoncopyable
{
public:
	
	explicit FFrameHitchDecorationRecorder(TNotNull<UTimecodeProvider*> InRecordedProvider, TNotNull<UTakeRecorder*> InTakeRecorder);
	~FFrameHitchDecorationRecorder();

private:

	/** The timecode provider being recorded. */
	const TWeakObjectPtr<UTimecodeProvider> WeakTimecodeProvider;

	/** Take recorder for which we are recording. */
	const TWeakObjectPtr<UTakeRecorder> WeakTakeRecorder;
	
	/** Passed in to TakeRecorderSourceHelpers::ProcessRecordedTimes to generate the track for original timecode. */
	TakesCore::FArrayOfRecordedTimePairs TargetTimecodeValues;

	/** Called when InTakeRecorder ticks during recording. */
	void OnTickRecording(UTakeRecorder* InTakeRecorder, const FQualifiedFrameTime& InCurrentFrameTime);
	
	/** Creates the tracks and adds them to UTakeRecorder. */
	void OnRecordingStopped(UTakeRecorder* TakeRecorder) const;
};
}


