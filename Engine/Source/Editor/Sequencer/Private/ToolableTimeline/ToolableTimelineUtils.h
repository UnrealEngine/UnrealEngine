// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MVVM/Views/KeyRenderer.h"
#include "MVVM/ViewModelPtr.h"

class FCurveEditor;
class ISequencer;
class FSequencer;
struct FSequencerSelectedKey;

namespace UE::Sequencer
{
	class FChannelModel;

	namespace ToolableTimeline
	{
		class FToolableTimeline;
	}
}

namespace UE::Sequencer::ToolableTimeline::Utils
{

/** Convert a SequencerCore FKeyRenderer hittest query to FSequencerSelectedKeys */
TSet<FSequencerSelectedKey> KeyRendererResultToSelectedKeys(const TArrayView<const FKeyRenderer::FKeysForModel>& InKeys);

/**  */
TOptional<FFrameTime> GetFirstKeyTime(const TSet<FSequencerSelectedKey>& InKeys);

/**
 * Determines the minimum and maximum key times from a given array of key times.
 * 
 * @param InKeyTimes The array of key times to process.
 * @param OutRange Reference to a variable that will be set to the range of key times.
 * 
 * @return True if the minimum and maximum times are different, false otherwise.
 */
bool GetMinMaxKeyRange(const TArray<FFrameNumber>& InKeyTimes, TRange<FFrameNumber>& OutRange);

/** Attempts to the the curve editor instance for a sequencer instance */
TSharedPtr<FCurveEditor> GetSequencerCurveEditor(const ISequencer& InSequencer);

/** Makes sure exclusive and inclusive frames are adjusted accordingly */
TRange<FFrameNumber> NormalizeRange(const TRange<FFrameNumber>& InRange);

/**  */
FString TickFrameToString(const ISequencer& InSequencer
	, const FFrameNumber& InFrame, const bool bInRemoveLeadingZeros, const bool bInUnsigned);

/**  */
TRange<FFrameNumber> MakeTickRangeFromDisplayFrame(const FFrameNumber InDisplayFrame
	, const FFrameRate& InDisplayRate, const FFrameRate& InTickResolution);

//TSet<FKeyHandle> GetAllCurveModelKeyHandles(FCurveModel& InCurveModel);

//TSet<FKeyHandle> GetAllChannelKeyHandles(FMovieSceneChannel& InChannel);

//bool AreKeyHandleSetsEqual(const TSet<FKeyHandle>& InA, const TSet<FKeyHandle>& InB);

TViewModelPtr<FChannelModel> FindChannelModelForCurve(const TSharedRef<FToolableTimeline>& InTimeline
	, FCurveModel& InCurveModel);

} // namespace UE::Sequencer::ToolableTimeline
