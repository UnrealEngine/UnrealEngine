// Copyright Epic Games, Inc. All Rights Reserved.

#include "Sequencer/ControlRigSwitchBoundaryInterface.h"

#include "ControlRig.h"
#include "ControlRigSpaceChannelEditors.h"
#include "Channels/MovieSceneChannelData.h"
#include "Channels/MovieSceneChannelProxy.h"
#include "Channels/MovieSceneFloatChannel.h"
#include "Sequencer/ControlRigSequencerHelpers.h"
#include "Sequencer/MovieSceneControlRigParameterSection.h"
#include "Sequencer/MovieSceneControlRigSpaceChannel.h"

namespace
{
	FMovieSceneControlRigSpaceChannel* AsSpaceChannel(const FSwitchBoundaryChannel& InBoundary)
	{
		return static_cast<FMovieSceneControlRigSpaceChannel*>(InBoundary.SwitchChannel);
	}
}

void FSpaceSwitchBoundaryInterface::GetSwitchChannels(UMovieSceneSection* InSection, TArray<FSwitchBoundaryChannel>& OutChannels)
{
	UMovieSceneControlRigParameterSection* CRSection = Cast<UMovieSceneControlRigParameterSection>(InSection);
	if (!CRSection)
	{
		return;
	}

	for (FSpaceControlNameAndChannel& SpaceAndChannel : CRSection->GetSpaceChannels())
	{
		FSwitchBoundaryChannel Boundary;
		Boundary.Section = InSection;
		Boundary.SwitchChannel = &SpaceAndChannel.SpaceCurve;
		Boundary.Owner = this;
		Boundary.ControlName = SpaceAndChannel.ControlName;
		Boundary.ChildHash = INDEX_NONE;
		OutChannels.Add(Boundary);
	}
}

void FSpaceSwitchBoundaryInterface::GetBoundaryFrames(const FSwitchBoundaryChannel& InBoundary, TArray<FFrameNumber>& OutFrames)
{
	FMovieSceneControlRigSpaceChannel* Space = AsSpaceChannel(InBoundary);
	if (!Space)
	{
		return;
	}

	const TArrayView<const FFrameNumber> Times = Space->GetData().GetTimes();
	for (const FFrameNumber& Time : Times)
	{
		FMovieSceneControlRigSpaceBaseKey CurrentValue, PreviousValue;
		Space->Evaluate(Time, CurrentValue);
		Space->Evaluate(Time - 1, PreviousValue);
		if (CurrentValue != PreviousValue)
		{
			OutFrames.Add(Time);
		}
	}
}

void FSpaceSwitchBoundaryInterface::GetSwitchKeys(const FSwitchBoundaryChannel& InBoundary, TArray<TPair<FKeyHandle, FFrameNumber>>& OutKeys)
{
	FMovieSceneControlRigSpaceChannel* Space = AsSpaceChannel(InBoundary);
	if (!Space)
	{
		return;
	}

	auto Data = Space->GetData();
	const TArrayView<const FFrameNumber> Times = Data.GetTimes();
	OutKeys.Reserve(OutKeys.Num() + Times.Num());
	for (int32 Index = 0; Index < Times.Num(); ++Index)
	{
		OutKeys.Add(TPair<FKeyHandle, FFrameNumber>(Data.GetHandle(Index), Times[Index]));
	}
}

void FSpaceSwitchBoundaryInterface::GetCompanionChannels(const FSwitchBoundaryChannel& InBoundary,
	TArray<FMovieSceneFloatChannel*>& OutFloatChannels, TArray<FMovieSceneDoubleChannel*>& OutDoubleChannels)
{
	UMovieSceneControlRigParameterSection* CRSection = Cast<UMovieSceneControlRigParameterSection>(InBoundary.Section.Get());
	if (!CRSection)
	{
		return;
	}

	UControlRig* ControlRig = CRSection->GetControlRig();
	if (!ControlRig)
	{
		return;
	}

	// GetInfoAndNumFloatChannels is the canonical resolver: it returns the control's channel-map entry and the number of
	// float channels its transform block occupies (derived from the control type), so this stays correct as control
	// types evolve instead of duplicating the type->count table here.
	const TPair<const FChannelMapInfo*, int32> ControlChannels =
		FControlRigSequencerHelpers::GetInfoAndNumFloatChannels(ControlRig, InBoundary.ControlName, CRSection);
	const FChannelMapInfo* ChannelInfo = ControlChannels.Key;
	const int32 NumChannels = ControlChannels.Value;
	if (!ChannelInfo || NumChannels == 0)
	{
		return;
	}

	const int32 ChannelIndex = ChannelInfo->ChannelIndex;
	const TArrayView<FMovieSceneFloatChannel*> AllFloatChannels = CRSection->GetChannelProxy().GetChannels<FMovieSceneFloatChannel>();
	for (int32 Offset = 0; Offset < NumChannels && (ChannelIndex + Offset) < AllFloatChannels.Num(); ++Offset)
	{
		OutFloatChannels.Add(AllFloatChannels[ChannelIndex + Offset]);
	}
}

FString FSpaceSwitchBoundaryInterface::DescribeBoundary(const FSwitchBoundaryChannel& InBoundary) const
{
	return FString::Printf(TEXT("Space(%s)"), *InBoundary.ControlName.ToString());
}

void FSpaceSwitchBoundaryInterface::OnSwitchKeyDeleted(const FSwitchBoundaryChannel& InBoundary,
	TArrayView<const FKeyAddOrDeleteEventItem> InDeletedItems, const TSharedPtr<ISequencer>& InSequencer)
{
	UMovieSceneControlRigParameterSection* Section = Cast<UMovieSceneControlRigParameterSection>(InBoundary.Section.Get());
	FMovieSceneControlRigSpaceChannel* SpaceChannel = AsSpaceChannel(InBoundary);
	if (!Section || !Section->GetControlRig() || !SpaceChannel || !InSequencer)
	{
		return;
	}

	for (const FKeyAddOrDeleteEventItem& EventItem : InDeletedItems)
	{
		FControlRigSpaceChannelHelpers::SequencerSpaceChannelKeyDeleted(
			Section->GetControlRig(), InSequencer.Get(), InBoundary.ControlName, SpaceChannel, Section, EventItem.Frame);
	}
}

void FSpaceSwitchBoundaryInterface::CompensateAtBoundary(const FSwitchBoundaryChannel& InBoundary, FFrameNumber InBoundaryTime,
	bool bCompPreviousTick, const TSharedPtr<ISequencer>& InSequencer)
{
	UMovieSceneControlRigParameterSection* Section = Cast<UMovieSceneControlRigParameterSection>(InBoundary.Section.Get());
	if (!Section || !Section->GetControlRig() || !InSequencer)
	{
		return;
	}

	// Re-key one side of the boundary (chosen by bCompPreviousTick) from the other side's pose to keep world continuity.
	FControlRigSpaceChannelHelpers::CompensateIfNeeded(
		Section->GetControlRig(), InSequencer.Get(), Section, TOptional<FFrameNumber>(InBoundaryTime), bCompPreviousTick);
}

void FSpaceSwitchBoundaryInterface::RecompensateTraversedFrames(const FSwitchBoundaryChannel& InBoundary,
	FFrameNumber InOldFrame, FFrameNumber InNewFrame, bool bOldFrameAuthored,
	const FSwitchBoundaryPairValues& InCarriedPair, const TSharedPtr<ISequencer>& InSequencer)
{
	if (InOldFrame == InNewFrame || !InSequencer)
	{
		return;
	}
	UMovieSceneControlRigParameterSection* Section = Cast<UMovieSceneControlRigParameterSection>(InBoundary.Section.Get());
	FMovieSceneControlRigSpaceChannel* SpaceChannel = AsSpaceChannel(InBoundary);
	if (!Section || !Section->GetControlRig() || !SpaceChannel)
	{
		return;
	}

	// The space channel key has NOT committed to InNewFrame yet at notify time (same assumption as the constraint
	// path - evaluating at InOldFrame gives the still-current boundary), so read the boundary spaces at InOldFrame.
	FMovieSceneControlRigSpaceBaseKey SpaceAfter, SpaceBefore;
	SpaceChannel->Evaluate(InOldFrame, SpaceAfter);
	SpaceChannel->Evaluate(InOldFrame - 1, SpaceBefore);
	if (SpaceAfter == SpaceBefore)
	{
		return; // no boundary at the current position -> nothing to recompensate
	}

	// Two behaviours: the switch's own pair follows it verbatim (steps 1-2, inside the shared helper), while authored
	// keys it sweeps past flip sides of the boundary and get re-expressed into the now-active space (step 0, below) so
	// the control does not pop.
	const bool bForward = InNewFrame > InOldFrame;

	TArray<FMovieSceneFloatChannel*> FloatChannels;
	TArray<FMovieSceneDoubleChannel*> DoubleChannels;
	GetCompanionChannels(InBoundary, FloatChannels, DoubleChannels);

	// The shared helper relocates the pair and re-solves tangents; this lambda supplies step 0 - re-expressing the
	// frames it reports as flipped into the space now active at them (per-frame, so an animated parent is not folded in).
	RelocateSweptSwitchBoundaryPair(FloatChannels, DoubleChannels, InOldFrame, InNewFrame, bOldFrameAuthored, InCarriedPair,
		[bForward, &SpaceAfter, &SpaceBefore, Section, &InSequencer, &InBoundary](const TArray<FFrameNumber>& FlipFrames)
		{
			// Every crossed frame flips the same direction within one move: forward captures the after-space, backward
			// the before-space, and re-keys into the space now active at the swept frames.
			const FMovieSceneControlRigSpaceBaseKey& CaptureSpace = bForward ? SpaceAfter : SpaceBefore;
			const FMovieSceneControlRigSpaceBaseKey& TargetSpace  = bForward ? SpaceBefore : SpaceAfter;
			FControlRigSpaceChannelHelpers::RecompensateFramesIntoSpace(
				Section->GetControlRig(), InSequencer.Get(), InBoundary.ControlName, Section, FlipFrames, CaptureSpace, TargetSpace);
		});
}
