// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Sequencer/SequencerSwitchBoundaryTracker.h"

/**
 * Switch-boundary adapter for constraint "active" channels. One adapter covers every constrained section type
 * (Control Rig control handles and scene-component handles alike); reactions delegate to FMovieSceneConstraintChannelHelper.
 */
class FConstraintSwitchBoundaryInterface : public ISwitchBoundaryInterface
{
public:
	// Exported (rather than the whole class): ControlRigEditor MakeShared<>s this adapter across the module boundary,
	// so it needs the out-of-line constructor/destructor and the vtable they anchor here. Every other method is only
	// ever invoked virtually through ISwitchBoundaryInterface, so it resolves from the vtable and needs no API tag.
	MOVIESCENETOOLS_API FConstraintSwitchBoundaryInterface();
	MOVIESCENETOOLS_API virtual ~FConstraintSwitchBoundaryInterface();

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
	// Keep-world scratch (modes 1/2), keyed by child hash: distinguishes distinct constraints dragged together. Two switch
	// keys of the SAME constraint (On/Off) share an entry (as does the tracker's per-boundary pair).
	struct FKeepWorldScratch
	{
		TOptional<FFrameNumber> Anchor;            // last InNewFrame; mismatch with InOldFrame means a new drag
		TOptional<FFrameNumber> DragStartFrame;    // switch frame at the drag's first event (hold-key frame)
		bool bDragStartAuthored = false;           // drag started on an authored frame
		TOptional<FTransform> DragStartWorld;      // child's world at the drag-start frame
		TMap<FFrameNumber, FTransform> OriginalWorlds; // swept keys' pre-compensation worlds
	};
	TMap<int32, FKeepWorldScratch> KeepWorldScratch;
};
