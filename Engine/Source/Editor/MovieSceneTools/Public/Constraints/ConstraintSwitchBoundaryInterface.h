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
};
