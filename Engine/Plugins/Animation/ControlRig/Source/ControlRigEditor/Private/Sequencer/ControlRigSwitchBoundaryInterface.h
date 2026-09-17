// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Sequencer/SequencerSwitchBoundaryTracker.h"

/**
 * Switch-boundary adapter for Control Rig space-switch channels. Lives in ControlRigEditor (not the generic
 * MovieSceneTools tracker) because it knows the space channel types; reactions delegate to FControlRigSpaceChannelHelpers.
 */
class FSpaceSwitchBoundaryInterface : public ISwitchBoundaryInterface
{
public:
	virtual void GetSwitchChannels(UMovieSceneSection* InSection, TArray<FSwitchBoundaryChannel>& OutChannels) override;
	virtual void GetBoundaryFrames(const FSwitchBoundaryChannel& InBoundary, TArray<FFrameNumber>& OutFrames) override;
	virtual void GetSwitchKeys(const FSwitchBoundaryChannel& InBoundary, TArray<TPair<FKeyHandle, FFrameNumber>>& OutKeys) override;
	virtual void GetCompanionChannels(const FSwitchBoundaryChannel& InBoundary,
		TArray<FMovieSceneFloatChannel*>& OutFloatChannels, TArray<FMovieSceneDoubleChannel*>& OutDoubleChannels) override;
	virtual FString DescribeBoundary(const FSwitchBoundaryChannel& InBoundary) const override;

	virtual void OnSwitchKeyDeleted(const FSwitchBoundaryChannel& InBoundary,
		TArrayView<const FKeyAddOrDeleteEventItem> InDeletedItems, const TSharedPtr<ISequencer>& InSequencer) override;

	virtual void CompensateAtBoundary(const FSwitchBoundaryChannel& InBoundary, FFrameNumber InBoundaryTime,
		bool bCompPreviousTick, const TSharedPtr<ISequencer>& InSequencer) override;
	virtual void RecompensateTraversedFrames(const FSwitchBoundaryChannel& InBoundary,
		FFrameNumber InOldFrame, FFrameNumber InNewFrame, bool bOldFrameAuthored,
		const FSwitchBoundaryPairValues& InCarriedPair, const TSharedPtr<ISequencer>& InSequencer) override;

	virtual void OnSwitchDragBegin() override;

private:
	// Keep-world scratch (mode 2), keyed by control name: distinguishes distinct controls dragged together. Two switch
	// keys of the SAME control share an entry (as does the tracker's per-boundary pair).
	struct FKeepWorldScratch
	{
		TOptional<FFrameNumber> Anchor;            // last InNewFrame; mismatch with InOldFrame means a new drag
		TOptional<FFrameNumber> DragStartFrame;    // switch frame at the drag's first event (hold-key frame)
		bool bDragStartAuthored = false;           // drag started on an authored frame
		TOptional<FTransform> DragStartWorld;      // control's world at the drag-start frame
	};
	TMap<FName, FKeepWorldScratch> KeepWorldScratch;
};
