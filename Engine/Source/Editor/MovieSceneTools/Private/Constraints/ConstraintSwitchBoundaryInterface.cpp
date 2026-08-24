// Copyright Epic Games, Inc. All Rights Reserved.

#include "Constraints/ConstraintSwitchBoundaryInterface.h"

#include "Channels/MovieSceneChannelData.h"
#include "Channels/MovieSceneDoubleChannel.h"
#include "Channels/MovieSceneFloatChannel.h"
#include "ConstraintChannel.h"
#include "Constraints/MovieSceneConstraintChannelHelper.h"
#include "ISequencer.h"
#include "LevelEditorViewport.h"
#include "MovieSceneSection.h"
#include "Sections/MovieSceneConstrainedSection.h"
#include "Transform/TransformableHandle.h"
#include "Transform/TransformConstraint.h"

namespace
{
	FMovieSceneConstraintChannel* AsActiveChannel(const FSwitchBoundaryChannel& InBoundary)
	{
		return static_cast<FMovieSceneConstraintChannel*>(InBoundary.SwitchChannel);
	}

	UTickableTransformConstraint* ResolveConstraint(const FSwitchBoundaryChannel& InBoundary)
	{
		UMovieSceneSection* Section = InBoundary.Section.Get();
		if (!Section)
		{
			return nullptr;
		}
		IMovieSceneConstrainedSection* ConstrainedSection = Cast<IMovieSceneConstrainedSection>(Section);
		if (!ConstrainedSection)
		{
			return nullptr;
		}
		return Cast<UTickableTransformConstraint>(ConstrainedSection->FindConstraint(InBoundary.SwitchChannel));
	}
}

FConstraintSwitchBoundaryInterface::FConstraintSwitchBoundaryInterface() = default;
FConstraintSwitchBoundaryInterface::~FConstraintSwitchBoundaryInterface() = default;

void FConstraintSwitchBoundaryInterface::GetSwitchChannels(UMovieSceneSection* InSection, TArray<FSwitchBoundaryChannel>& OutChannels)
{
	IMovieSceneConstrainedSection* ConstrainedSection = Cast<IMovieSceneConstrainedSection>(InSection);
	if (!ConstrainedSection)
	{
		return;
	}

	for (FConstraintAndActiveChannel& Channel : ConstrainedSection->GetConstraintsChannels())
	{
		UTickableTransformConstraint* Constraint = Cast<UTickableTransformConstraint>(Channel.GetConstraint().Get());
		if (!Constraint)
		{
			continue;
		}

		FSwitchBoundaryChannel Boundary;
		Boundary.Section = InSection;
		Boundary.SwitchChannel = &Channel.ActiveChannel;
		Boundary.Owner = this;
		Boundary.ControlName = NAME_None;
		Boundary.ChildHash = Constraint->GetTargetHash();
		OutChannels.Add(Boundary);
	}
}

void FConstraintSwitchBoundaryInterface::GetBoundaryFrames(const FSwitchBoundaryChannel& InBoundary, TArray<FFrameNumber>& OutFrames)
{
	FMovieSceneConstraintChannel* Active = AsActiveChannel(InBoundary);
	if (!Active)
	{
		return;
	}

	const TArrayView<const FFrameNumber> Times = Active->GetData().GetTimes();
	for (const FFrameNumber& Time : Times)
	{
		bool CurrentValue = false, PreviousValue = false;
		Active->Evaluate(Time, CurrentValue);
		Active->Evaluate(Time - 1, PreviousValue);
		if (CurrentValue != PreviousValue)
		{
			OutFrames.Add(Time);
		}
	}
}

void FConstraintSwitchBoundaryInterface::GetSwitchKeys(const FSwitchBoundaryChannel& InBoundary, TArray<TPair<FKeyHandle, FFrameNumber>>& OutKeys)
{
	FMovieSceneConstraintChannel* Active = AsActiveChannel(InBoundary);
	if (!Active)
	{
		return;
	}

	auto Data = Active->GetData();
	const TArrayView<const FFrameNumber> Times = Data.GetTimes();
	OutKeys.Reserve(OutKeys.Num() + Times.Num());
	for (int32 Index = 0; Index < Times.Num(); ++Index)
	{
		OutKeys.Add(TPair<FKeyHandle, FFrameNumber>(Data.GetHandle(Index), Times[Index]));
	}
}

void FConstraintSwitchBoundaryInterface::GetCompanionChannels(const FSwitchBoundaryChannel& InBoundary,
	TArray<FMovieSceneFloatChannel*>& OutFloatChannels, TArray<FMovieSceneDoubleChannel*>& OutDoubleChannels)
{
	UMovieSceneSection* Section = InBoundary.Section.Get();
	UTickableTransformConstraint* Constraint = ResolveConstraint(InBoundary);
	if (!Section || !Constraint)
	{
		return;
	}

	UTransformableHandle* Handle = Constraint->ChildTRSHandle;
	if (!Handle)
	{
		return;
	}

	for (FMovieSceneFloatChannel* Channel : Handle->GetFloatChannels(Section))
	{
		OutFloatChannels.Add(Channel);
	}
	for (FMovieSceneDoubleChannel* Channel : Handle->GetDoubleChannels(Section))
	{
		OutDoubleChannels.Add(Channel);
	}
}

FString FConstraintSwitchBoundaryInterface::DescribeBoundary(const FSwitchBoundaryChannel& InBoundary) const
{
	return FString::Printf(TEXT("Constraint(childHash=%d)"), InBoundary.ChildHash);
}

void FConstraintSwitchBoundaryInterface::OnSwitchKeyDeleted(const FSwitchBoundaryChannel& InBoundary,
	TArrayView<const FKeyAddOrDeleteEventItem> InDeletedItems, const TSharedPtr<ISequencer>& InSequencer)
{
	// bDoNotCompensate suppresses this during bakes / other reactions.
	if (FMovieSceneConstraintChannelHelper::bDoNotCompensate)
	{
		return;
	}

	UMovieSceneSection* Section = InBoundary.Section.Get();
	UTickableTransformConstraint* Constraint = ResolveConstraint(InBoundary);
	FMovieSceneConstraintChannel* Active = AsActiveChannel(InBoundary);
	if (!Section || !Constraint || !Active || !InSequencer)
	{
		return;
	}

	for (const FKeyAddOrDeleteEventItem& EventItem : InDeletedItems)
	{
		FMovieSceneConstraintChannelHelper::HandleConstraintKeyDeleted(
			Constraint, Active, InSequencer, Section, EventItem.Frame);
	}
}

void FConstraintSwitchBoundaryInterface::CompensateAtBoundary(const FSwitchBoundaryChannel& InBoundary, FFrameNumber InBoundaryTime,
	bool bCompPreviousTick, const TSharedPtr<ISequencer>& InSequencer)
{
	IMovieSceneConstrainedSection* ConstrainedSection = Cast<IMovieSceneConstrainedSection>(InBoundary.Section.Get());
	if (!ConstrainedSection || !InSequencer)
	{
		return;
	}

	// Re-key one side of the boundary (chosen by bCompPreviousTick) from the other side's pose to keep world continuity.
	FMovieSceneConstraintChannelHelper::CompensateIfNeeded(
		InSequencer, ConstrainedSection, TOptional<FFrameNumber>(InBoundaryTime), bCompPreviousTick, InBoundary.ChildHash);
}

void FConstraintSwitchBoundaryInterface::RecompensateTraversedFrames(const FSwitchBoundaryChannel& InBoundary,
	FFrameNumber InOldFrame, FFrameNumber InNewFrame, bool bOldFrameAuthored,
	const FSwitchBoundaryPairValues& InCarriedPair, const TSharedPtr<ISequencer>& InSequencer)
{
	if (InOldFrame == InNewFrame || !InSequencer || FMovieSceneConstraintChannelHelper::bDoNotCompensate)
	{
		return;
	}

	UMovieSceneSection* Section = InBoundary.Section.Get();
	FMovieSceneConstraintChannel* Active = AsActiveChannel(InBoundary);
	if (!Section || !Active)
	{
		return;
	}

	// The active key has NOT committed to InNewFrame yet at notify time (same assumption as the space path -
	// evaluating at InOldFrame gives the still-current boundary), so read the active state at InOldFrame.
	bool bActiveAfter = false, bActiveBefore = false;
	Active->Evaluate(InOldFrame, bActiveAfter);
	Active->Evaluate(InOldFrame - 1, bActiveBefore);
	if (bActiveAfter == bActiveBefore)
	{
		return; // no boundary at the current position -> nothing to recompensate
	}

	// Two behaviours: the switch's own pair follows it verbatim (steps 1-2, inside the shared helper), while authored
	// keys it sweeps past flip sides of the boundary and get re-expressed into the now-active state (step 0, below) so
	// the child does not pop.
	const bool bForward = InNewFrame > InOldFrame;

	// Defense-in-depth: the relocation below only moves raw values and never routes through the constraint key APIs,
	// but constrained sections have a double-transform hazard from reactions firing mid-edit.
	TGuardValue<bool> CompensateGuard(FMovieSceneConstraintChannelHelper::bDoNotCompensate, true);

	TArray<FMovieSceneFloatChannel*> FloatChannels;
	TArray<FMovieSceneDoubleChannel*> DoubleChannels;
	GetCompanionChannels(InBoundary, FloatChannels, DoubleChannels);

	// The shared helper relocates the pair and re-solves tangents; this lambda supplies step 0 - re-expressing the
	// frames it reports as flipped into the state now active at them. Constraints that do not compensate, or that lack a
	// resolvable child handle, leave the swept keys untouched.
	RelocateSweptSwitchBoundaryPair(FloatChannels, DoubleChannels, InOldFrame, InNewFrame, bOldFrameAuthored, InCarriedPair,
		[&InBoundary, bForward, bActiveBefore, bActiveAfter, &InSequencer, Section, &FloatChannels, &DoubleChannels](const TArray<FFrameNumber>& FlipFrames)
		{
			// 0) Recompensate authored keys the switch sweeps past: each flips sides of the boundary, so re-express its
			//    world pose into the now-active state (evaluated per-frame so an animated target is not folded in).
			UTickableTransformConstraint* Constraint = ResolveConstraint(InBoundary);
			UTransformableHandle* ChildHandle = Constraint ? Constraint->ChildTRSHandle.Get() : nullptr;
			if (!Constraint || !ChildHandle || !Constraint->NeedsCompensation())
			{
				return;
			}

			// ComputeLocalTransforms seeds index 0 with FlipFrames[0]-1, so the list must be sorted for that seed to sit
			// just before the first key; the helper reports flip frames in set-iteration order, so sort a local copy.
			TArray<FFrameNumber> SortedFlipFrames = FlipFrames;
			SortedFlipFrames.Sort();

			// Every crossed frame flips the same direction within one move: forward takes the before-state, backward the
			// after-state. bToActive is the state now active at the swept frames.
			const bool bTargetActive = bForward ? bActiveBefore : bActiveAfter;

			// ComputeLocalTransforms runs the constraint solve in the editing world. A null world leaves ChildLocals
			// empty and the size guard below skips the re-key rather than writing garbage.
			UWorld* World = GCurrentLevelEditingViewportClient ? GCurrentLevelEditingViewportClient->GetWorld() : nullptr;
			FCompensationEvaluator Evaluator(Constraint);
			FCompensationEvaluator::FEvalParameters EvalParams(InSequencer, SortedFlipFrames);
			EvalParams.bToActive = bTargetActive;
			Evaluator.ComputeLocalTransforms(World, EvalParams);

			TArray<FTransform>& ChildLocals = Evaluator.ChildLocals;
			if (ChildLocals.Num() == SortedFlipFrames.Num() + 1)
			{
				// Index 0 is the FlipFrames[0]-1 seed sample; drop it so ChildLocals aligns 1:1 with SortedFlipFrames.
				ChildLocals.RemoveAt(0);

				// AddTransformKeys fabricates keys on every channel it keys; record which channels already held a key at
				// each frame so the fabricated ones can be pruned after the write.
				TArray<TSet<FFrameNumber>> FloatPreExisting;
				TArray<TSet<FFrameNumber>> DoublePreExisting;
				FloatPreExisting.SetNum(FloatChannels.Num());
				DoublePreExisting.SetNum(DoubleChannels.Num());
				for (int32 ChannelIndex = 0; ChannelIndex < FloatChannels.Num(); ++ChannelIndex)
				{
					FMovieSceneFloatChannel* Channel = FloatChannels[ChannelIndex];
					if (Channel)
					{
						const TArrayView<const FFrameNumber> Times = Channel->GetData().GetTimes();
						for (const FFrameNumber& Frame : SortedFlipFrames)
						{
							if (Times.Contains(Frame))
							{
								FloatPreExisting[ChannelIndex].Add(Frame);
							}
						}
					}
				}
				for (int32 ChannelIndex = 0; ChannelIndex < DoubleChannels.Num(); ++ChannelIndex)
				{
					FMovieSceneDoubleChannel* Channel = DoubleChannels[ChannelIndex];
					if (Channel)
					{
						const TArrayView<const FFrameNumber> Times = Channel->GetData().GetTimes();
						for (const FFrameNumber& Frame : SortedFlipFrames)
						{
							if (Times.Contains(Frame))
							{
								DoublePreExisting[ChannelIndex].Add(Frame);
							}
						}
					}
				}

				ChildHandle->AddTransformKeys(SortedFlipFrames, ChildLocals, Constraint->GetChannelsToKey(),
					InSequencer->GetFocusedTickResolution(), Section);

				// Prune every key AddTransformKeys fabricated on a channel that held none at that swept frame, leaving
				// recompensated keys only where the user had actually authored one.
				auto PruneFabricatedKeys = [&SortedFlipFrames](auto* Channel, const TSet<FFrameNumber>& PreExisting)
				{
					if (!Channel)
					{
						return;
					}
					for (const FFrameNumber& Frame : SortedFlipFrames)
					{
						if (PreExisting.Contains(Frame))
						{
							continue;
						}
						auto Data = Channel->GetData();
						const TArrayView<const FFrameNumber> Times = Data.GetTimes();
						for (int32 Index = 0; Index < Times.Num(); ++Index)
						{
							if (Times[Index] == Frame)
							{
								Data.RemoveKey(Index);
								break;
							}
						}
					}
				};
				for (int32 ChannelIndex = 0; ChannelIndex < FloatChannels.Num(); ++ChannelIndex)
				{
					PruneFabricatedKeys(FloatChannels[ChannelIndex], FloatPreExisting[ChannelIndex]);
				}
				for (int32 ChannelIndex = 0; ChannelIndex < DoubleChannels.Num(); ++ChannelIndex)
				{
					PruneFabricatedKeys(DoubleChannels[ChannelIndex], DoublePreExisting[ChannelIndex]);
				}
			}
		});
}
