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

void FConstraintSwitchBoundaryInterface::OnSwitchDragBegin()
{
	KeepWorldScratch.Reset();
}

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

	// The switch's own pair follows it verbatim (shared helper); the swept keys are re-expressed into the now-active state.
	const bool bForward = InNewFrame > InOldFrame;

	// Defense-in-depth: the relocation below only moves raw values and never routes through the constraint key APIs,
	// but constrained sections have a double-transform hazard from reactions firing mid-edit.
	TGuardValue<bool> CompensateGuard(FMovieSceneConstraintChannelHelper::bDoNotCompensate, true);

	TArray<FMovieSceneFloatChannel*> FloatChannels;
	TArray<FMovieSceneDoubleChannel*> DoubleChannels;
	GetCompanionChannels(InBoundary, FloatChannels, DoubleChannels);

	// Whether the drag landed the boundary on a pre-existing companion key (checked before relocate writes the pair there).
	bool bLandedOnKey = false;
	for (const FMovieSceneFloatChannel* Channel : FloatChannels) { if (Channel && Channel->GetData().GetTimes().Contains(InNewFrame)) { bLandedOnKey = true; break; } }
	for (const FMovieSceneDoubleChannel* Channel : DoubleChannels) { if (Channel && Channel->GetData().GetTimes().Contains(InNewFrame)) { bLandedOnKey = true; break; } }

	// Keep-world scratch, keyed by child hash (see the struct decl for the same-constraint caveat).
	FKeepWorldScratch& Scratch = KeepWorldScratch.FindOrAdd(InBoundary.ChildHash);

	// Keep-world modes (1/2/3): stash the destination key's ORIGINAL world before CompensateKey rewrites it, so a later sweep
	// re-expresses the authored world, not the offset.
	if (GetSwitchBoundaryOccupiedLandingMode() != 0)
	{
		// New drag of this key (anchor no longer continues): reset its scratch.
		if (Scratch.Anchor.IsSet() && Scratch.Anchor.GetValue() != InOldFrame)
		{
			Scratch.DragStartFrame.Reset();
			Scratch.bDragStartAuthored = false;
			Scratch.OriginalWorlds.Reset();
		}
		if (!Scratch.DragStartFrame.IsSet())
		{
			Scratch.DragStartFrame = InOldFrame;
			// Whether the drag started on an authored frame (the remove branch below skips deleting the user's key there).
			Scratch.bDragStartAuthored = bOldFrameAuthored;
			// The child's world at the drag-start frame, for the hold key.
			Scratch.DragStartWorld.Reset();
			if (UTickableTransformConstraint* StartConstraint = ResolveConstraint(InBoundary))
			{
				UWorld* StartWorld = GCurrentLevelEditingViewportClient ? GCurrentLevelEditingViewportClient->GetWorld() : nullptr;
				FCompensationEvaluator StartEvaluator(StartConstraint);
				TArray<FFrameNumber> StartFrames;
				StartFrames.Add(InOldFrame);
				FCompensationEvaluator::FEvalParameters StartParams(InSequencer, StartFrames);
				StartEvaluator.ComputeLocalTransforms(StartWorld, StartParams);
				if (StartEvaluator.ChildGlobals.Num() == 2) // [InOldFrame-1 seed, InOldFrame]
				{
					Scratch.DragStartWorld = StartEvaluator.ChildGlobals[1];
				}
			}
		}

		auto AnyCompanionKeyAt = [&FloatChannels, &DoubleChannels](FFrameNumber Frame) -> bool
		{
			for (const FMovieSceneFloatChannel* Channel : FloatChannels) { if (Channel && Channel->GetData().GetTimes().Contains(Frame)) { return true; } }
			for (const FMovieSceneDoubleChannel* Channel : DoubleChannels) { if (Channel && Channel->GetData().GetTimes().Contains(Frame)) { return true; } }
			return false;
		};
		if (!Scratch.OriginalWorlds.Contains(InNewFrame) && AnyCompanionKeyAt(InNewFrame))
		{
			UWorld* CaptureWorld = GCurrentLevelEditingViewportClient ? GCurrentLevelEditingViewportClient->GetWorld() : nullptr;
			if (UTickableTransformConstraint* CaptureConstraint = ResolveConstraint(InBoundary))
			{
				FCompensationEvaluator CaptureEvaluator(CaptureConstraint);
				TArray<FFrameNumber> CaptureFrames;
				CaptureFrames.Add(InNewFrame);
				FCompensationEvaluator::FEvalParameters CaptureParams(InSequencer, CaptureFrames);
				CaptureEvaluator.ComputeLocalTransforms(CaptureWorld, CaptureParams);
				if (CaptureEvaluator.ChildGlobals.Num() == 2) // [InNewFrame-1 seed, InNewFrame]
				{
					Scratch.OriginalWorlds.Add(InNewFrame, CaptureEvaluator.ChildGlobals[1]);
				}
			}
		}

		Scratch.Anchor = InNewFrame;
	}

	// Mode 3: sample the child's existing world at the boundary's own frames now (pre-commit), re-keyed after compensation below.
	TOptional<FTransform> BoundaryWorldNew, BoundaryWorldPrev;
	if (GetSwitchBoundaryOccupiedLandingMode() == 3)
	{
		if (UTickableTransformConstraint* BoundaryConstraint = ResolveConstraint(InBoundary))
		{
			UWorld* BoundaryWorld = GCurrentLevelEditingViewportClient ? GCurrentLevelEditingViewportClient->GetWorld() : nullptr;
			FCompensationEvaluator BoundaryEvaluator(BoundaryConstraint);
			TArray<FFrameNumber> BoundaryFrames;
			BoundaryFrames.Add(InNewFrame - 1);
			BoundaryFrames.Add(InNewFrame);
			FCompensationEvaluator::FEvalParameters BoundaryParams(InSequencer, BoundaryFrames);
			BoundaryEvaluator.ComputeLocalTransforms(BoundaryWorld, BoundaryParams);
			if (BoundaryEvaluator.ChildGlobals.Num() == 3) // [InNewFrame-2 seed, InNewFrame-1, InNewFrame]
			{
				BoundaryWorldPrev = BoundaryEvaluator.ChildGlobals[1];
				BoundaryWorldNew = BoundaryEvaluator.ChildGlobals[2];
			}
		}
	}

	// Swept keys' pre-commit worlds, re-expressed into the now-active constraint space in the deferred block below.
	TArray<FFrameNumber> DeferredFrames;
	TArray<FTransform> DeferredWorlds;

	// The shared helper relocates the pair and re-solves tangents; this lambda handles the frames it reports as flipped.
	RelocateSweptSwitchBoundaryPair(FloatChannels, DoubleChannels, InOldFrame, InNewFrame, bOldFrameAuthored, InCarriedPair,
		[this, &InBoundary, bForward, bActiveBefore, bActiveAfter, &InSequencer, &FloatChannels, &DoubleChannels, InOldFrame, &InCarriedPair, &DeferredFrames, &DeferredWorlds, &Scratch](const TArray<FFrameNumber>& FlipFrames)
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

			// Mode 0 imposes ONLY when entering (bTargetActive): leaving turns the constraint off, so the child goes to its
			// free local (== keep-world) and there's no offset to impose. (Spaces always have an offset -> impose both ways.)
			if (bTargetActive && GetSwitchBoundaryOccupiedLandingMode() == 0)
			{
				const FFrameNumber InsideFrame = bActiveAfter ? InOldFrame : (InOldFrame - 1);
				for (int32 Index = 0; Index < FloatChannels.Num(); ++Index)
				{
					FMovieSceneFloatChannel* Channel = FloatChannels[Index];
					if (!Channel)
					{
						continue;
					}
					TOptional<FMovieSceneFloatValue> InsideVal = bActiveAfter
						? (InCarriedPair.FloatT.IsValidIndex(Index)  ? InCarriedPair.FloatT[Index]  : TOptional<FMovieSceneFloatValue>())
						: (InCarriedPair.FloatT1.IsValidIndex(Index) ? InCarriedPair.FloatT1[Index] : TOptional<FMovieSceneFloatValue>());
					auto Data = Channel->GetData();
					if (!InsideVal.IsSet())
					{
						const TArrayView<const FFrameNumber> Times = Data.GetTimes();
						for (int32 K = 0; K < Times.Num(); ++K) { if (Times[K] == InsideFrame) { InsideVal = Data.GetValues()[K]; break; } }
					}
					if (!InsideVal.IsSet())
					{
						continue;
					}
					for (const FFrameNumber& Frame : SortedFlipFrames)
					{
						const TArrayView<const FFrameNumber> Times = Data.GetTimes();
						for (int32 K = 0; K < Times.Num(); ++K) { if (Times[K] == Frame) { Data.GetValues()[K] = InsideVal.GetValue(); break; } }
					}
				}
				for (int32 Index = 0; Index < DoubleChannels.Num(); ++Index)
				{
					FMovieSceneDoubleChannel* Channel = DoubleChannels[Index];
					if (!Channel)
					{
						continue;
					}
					TOptional<FMovieSceneDoubleValue> InsideVal = bActiveAfter
						? (InCarriedPair.DoubleT.IsValidIndex(Index)  ? InCarriedPair.DoubleT[Index]  : TOptional<FMovieSceneDoubleValue>())
						: (InCarriedPair.DoubleT1.IsValidIndex(Index) ? InCarriedPair.DoubleT1[Index] : TOptional<FMovieSceneDoubleValue>());
					auto Data = Channel->GetData();
					if (!InsideVal.IsSet())
					{
						const TArrayView<const FFrameNumber> Times = Data.GetTimes();
						for (int32 K = 0; K < Times.Num(); ++K) { if (Times[K] == InsideFrame) { InsideVal = Data.GetValues()[K]; break; } }
					}
					if (!InsideVal.IsSet())
					{
						continue;
					}
					for (const FFrameNumber& Frame : SortedFlipFrames)
					{
						const TArrayView<const FFrameNumber> Times = Data.GetTimes();
						for (int32 K = 0; K < Times.Num(); ++K) { if (Times[K] == Frame) { Data.GetValues()[K] = InsideVal.GetValue(); break; } }
					}
				}
				return;
			}

			// Keep-world (modes 1/2/3), entering AND leaving: capture each swept key's authored world now (pre-commit) and
			// re-express it in the deferred block after CompensateKey, so that compensation can't clobber a landed-on key.
			{
				UWorld* CaptureWorld = GCurrentLevelEditingViewportClient ? GCurrentLevelEditingViewportClient->GetWorld() : nullptr;
				FCompensationEvaluator SampleEvaluator(Constraint);
				FCompensationEvaluator::FEvalParameters SampleParams(InSequencer, SortedFlipFrames);
				SampleParams.bToActive = bTargetActive;
				SampleEvaluator.ComputeLocalTransforms(CaptureWorld, SampleParams);
				if (SampleEvaluator.ChildGlobals.Num() == SortedFlipFrames.Num() + 1)
				{
					SampleEvaluator.ChildGlobals.RemoveAt(0); // drop the FlipFrames[0]-1 seed
					for (int32 FrameIndex = 0; FrameIndex < SortedFlipFrames.Num(); ++FrameIndex)
					{
						const FFrameNumber SweptFrame = SortedFlipFrames[FrameIndex];
						// Prefer the pre-compensation stashed world; fall back to the freshly-sampled one.
						const FTransform* Stashed = Scratch.OriginalWorlds.Find(SweptFrame);
						DeferredFrames.Add(SweptFrame);
						DeferredWorlds.Add(Stashed ? *Stashed : SampleEvaluator.ChildGlobals[FrameIndex]);
					}
				}
			}
		});

	// Commit the switch key to InNewFrame now (the drag's own notify lands later; idempotent) so the constraint solves
	// ACTIVE there, then CompensateKey below recomputes the boundary's outside side to match the inside world.
	if (Active)
	{
		auto Data = Active->GetData();
		const TArrayView<const FFrameNumber> Times = Data.GetTimes();
		bool bAlreadyAtNew = false;
		int32 OldIndex = INDEX_NONE;
		for (int32 Index = 0; Index < Times.Num(); ++Index)
		{
			if (Times[Index] == InNewFrame) { bAlreadyAtNew = true; break; }
			if (Times[Index] == InOldFrame) { OldIndex = Index; }
		}
		if (!bAlreadyAtNew && OldIndex != INDEX_NONE)
		{
			Data.MoveKey(OldIndex, InNewFrame);
		}
	}

	// Compensate the boundary before re-expressing the swept keys below: CompensateIfNeeded re-keys the constrained range,
	// so the swept re-key and the hold key must run after it.
	{
		const bool bCompPreviousTick = bActiveAfter;
		TGuardValue<bool> AllowCompensate(FMovieSceneConstraintChannelHelper::bDoNotCompensate, false);
		CompensateAtBoundary(InBoundary, InNewFrame, bCompPreviousTick, InSequencer);
	}

	// Re-express each captured swept world into the now-active constraint space, keying only channels that already had a
	// key there (prune the rest).
	if (DeferredFrames.Num() > 0)
	{
		UWorld* World = GCurrentLevelEditingViewportClient ? GCurrentLevelEditingViewportClient->GetWorld() : nullptr;
		UTickableTransformConstraint* Constraint = ResolveConstraint(InBoundary);
		UTransformableHandle* ChildHandle = Constraint ? Constraint->ChildTRSHandle.Get() : nullptr;
		if (World && Constraint && ChildHandle)
		{
			auto RemoveKeyAtFrame = [](auto* Channel, FFrameNumber Frame)
			{
				if (!Channel)
				{
					return;
				}
				auto Data = Channel->GetData();
				const TArrayView<const FFrameNumber> Times = Data.GetTimes();
				for (int32 K = 0; K < Times.Num(); ++K)
				{
					if (Times[K] == Frame) { Data.RemoveKey(K); return; }
				}
			};
			const FFrameRate TickResolution = InSequencer->GetFocusedTickResolution();
			const EMovieSceneTransformChannel ChannelsToKey = Constraint->GetChannelsToKey();
			for (int32 FrameIndex = 0; FrameIndex < DeferredFrames.Num(); ++FrameIndex)
			{
				const FFrameNumber Frame = DeferredFrames[FrameIndex];
				TArray<bool> FloatHadKey, DoubleHadKey;
				FloatHadKey.SetNum(FloatChannels.Num());
				DoubleHadKey.SetNum(DoubleChannels.Num());
				for (int32 C = 0; C < FloatChannels.Num(); ++C) { FloatHadKey[C] = FloatChannels[C] && FloatChannels[C]->GetData().GetTimes().Contains(Frame); }
				for (int32 C = 0; C < DoubleChannels.Num(); ++C) { DoubleHadKey[C] = DoubleChannels[C] && DoubleChannels[C]->GetData().GetTimes().Contains(Frame); }

				FCompensationEvaluator Evaluator(Constraint);
				Evaluator.ComputeLocalToKeepWorld(World, InSequencer, Frame, DeferredWorlds[FrameIndex]);
				if (Evaluator.ChildLocals.Num() != 1)
				{
					continue;
				}

				TArray<FFrameNumber> WriteFrames;
				WriteFrames.Add(Frame);
				TArray<FTransform> WriteLocals;
				WriteLocals.Add(Evaluator.ChildLocals[0]);
				ChildHandle->AddTransformKeys(WriteFrames, WriteLocals, ChannelsToKey, TickResolution, Section);

				for (int32 C = 0; C < FloatChannels.Num(); ++C) { if (!FloatHadKey[C]) { RemoveKeyAtFrame(FloatChannels[C], Frame); } }
				for (int32 C = 0; C < DoubleChannels.Num(); ++C) { if (!DoubleHadKey[C]) { RemoveKeyAtFrame(DoubleChannels[C], Frame); } }
			}
		}
	}

	// Mode 3: re-express the boundary's own pair to the child's existing world on each sub-tick side (keeps world, offset changes).
	if (GetSwitchBoundaryOccupiedLandingMode() == 3 && (BoundaryWorldNew.IsSet() || BoundaryWorldPrev.IsSet()))
	{
		UWorld* World = GCurrentLevelEditingViewportClient ? GCurrentLevelEditingViewportClient->GetWorld() : nullptr;
		UTickableTransformConstraint* Constraint = ResolveConstraint(InBoundary);
		UTransformableHandle* ChildHandle = Constraint ? Constraint->ChildTRSHandle.Get() : nullptr;
		if (World && Constraint && ChildHandle)
		{
			auto RemoveKeyAtFrame = [](auto* Channel, FFrameNumber Frame)
			{
				if (!Channel) { return; }
				auto Data = Channel->GetData();
				const TArrayView<const FFrameNumber> Times = Data.GetTimes();
				for (int32 K = 0; K < Times.Num(); ++K) { if (Times[K] == Frame) { Data.RemoveKey(K); return; } }
			};
			const FFrameRate TickResolution = InSequencer->GetFocusedTickResolution();
			const EMovieSceneTransformChannel ChannelsToKey = Constraint->GetChannelsToKey();
			const FFrameNumber PairFrames[2] = { InNewFrame, InNewFrame - 1 };
			const TOptional<FTransform> PairWorlds[2] = { BoundaryWorldNew, BoundaryWorldPrev };
			for (int32 B = 0; B < 2; ++B)
			{
				if (!PairWorlds[B].IsSet()) { continue; }
				const FFrameNumber Frame = PairFrames[B];
				// Skip a frame the deferred swept loop already re-keyed to the same world (backward drag lands the boundary on a swept key).
				if (DeferredFrames.Contains(Frame)) { continue; }
				TArray<bool> FloatHadKey, DoubleHadKey;
				FloatHadKey.SetNum(FloatChannels.Num());
				DoubleHadKey.SetNum(DoubleChannels.Num());
				for (int32 C = 0; C < FloatChannels.Num(); ++C) { FloatHadKey[C] = FloatChannels[C] && FloatChannels[C]->GetData().GetTimes().Contains(Frame); }
				for (int32 C = 0; C < DoubleChannels.Num(); ++C) { DoubleHadKey[C] = DoubleChannels[C] && DoubleChannels[C]->GetData().GetTimes().Contains(Frame); }

				FCompensationEvaluator Evaluator(Constraint);
				Evaluator.ComputeLocalToKeepWorld(World, InSequencer, Frame, PairWorlds[B].GetValue());
				if (Evaluator.ChildLocals.Num() != 1) { continue; }

				TArray<FFrameNumber> WriteFrames; WriteFrames.Add(Frame);
				TArray<FTransform> WriteLocals; WriteLocals.Add(Evaluator.ChildLocals[0]);
				ChildHandle->AddTransformKeys(WriteFrames, WriteLocals, ChannelsToKey, TickResolution, Section);

				for (int32 C = 0; C < FloatChannels.Num(); ++C) { if (!FloatHadKey[C]) { RemoveKeyAtFrame(FloatChannels[C], Frame); } }
				for (int32 C = 0; C < DoubleChannels.Num(); ++C) { if (!DoubleHadKey[C]) { RemoveKeyAtFrame(DoubleChannels[C], Frame); } }
			}
		}
	}

	// Mode 2/3: also restore a hold key at the drag-start frame (mode 2 when the drag swept/landed on a key, mode 3 always).
	const int32 HoldMode = GetSwitchBoundaryOccupiedLandingMode();
	if ((HoldMode == 2 || HoldMode == 3) && Scratch.DragStartFrame.IsSet())
	{
		const FFrameNumber StartFrame = Scratch.DragStartFrame.GetValue();
		const FFrameNumber Lo = FMath::Min(StartFrame, InNewFrame);
		const FFrameNumber Hi = FMath::Max(StartFrame, InNewFrame);
		// Net-swept = a companion key strictly between the drag-start and current boundary (excluding the sub-tick pair).
		auto IsSweptUserKey = [Lo, Hi, InNewFrame, StartFrame](FFrameNumber F) -> bool
		{
			return F > Lo && F < Hi && F != (InNewFrame - 1) && F != (StartFrame - 1);
		};
		bool bNetSwept = false;
		for (const FMovieSceneFloatChannel* Channel : FloatChannels)
		{
			if (!Channel) { continue; }
			for (const FFrameNumber& T : Channel->GetData().GetTimes()) { if (IsSweptUserKey(T)) { bNetSwept = true; break; } }
			if (bNetSwept) { break; }
		}
		if (!bNetSwept)
		{
			for (const FMovieSceneDoubleChannel* Channel : DoubleChannels)
			{
				if (!Channel) { continue; }
				for (const FFrameNumber& T : Channel->GetData().GetTimes()) { if (IsSweptUserKey(T)) { bNetSwept = true; break; } }
				if (bNetSwept) { break; }
			}
		}

		// Add the hold key when the drag swept past a key, landed on one, or in mode 3 always (never at the boundary's own pair).
		const bool bAtBoundaryPair = (StartFrame == InNewFrame || StartFrame == InNewFrame - 1);
		const bool bShouldHold = !bAtBoundaryPair && (HoldMode == 3 || bNetSwept || bLandedOnKey);
		if (bShouldHold && Scratch.DragStartWorld.IsSet())
		{
			// Restore the hold key at the drag-start frame from its captured world (keep world, not the raw local).
			UWorld* HoldWorld = GCurrentLevelEditingViewportClient ? GCurrentLevelEditingViewportClient->GetWorld() : nullptr;
			UTickableTransformConstraint* HoldConstraint = ResolveConstraint(InBoundary);
			UTransformableHandle* HoldChildHandle = HoldConstraint ? HoldConstraint->ChildTRSHandle.Get() : nullptr;
			if (HoldWorld && HoldConstraint && HoldChildHandle)
			{
				FCompensationEvaluator HoldEvaluator(HoldConstraint);
				HoldEvaluator.ComputeLocalToKeepWorld(HoldWorld, InSequencer, StartFrame, Scratch.DragStartWorld.GetValue());
				if (HoldEvaluator.ChildLocals.Num() == 1)
				{
					TArray<FFrameNumber> WriteFrames;
					WriteFrames.Add(StartFrame);
					TArray<FTransform> WriteLocals;
					WriteLocals.Add(HoldEvaluator.ChildLocals[0]);
					HoldChildHandle->AddTransformKeys(WriteFrames, WriteLocals, HoldConstraint->GetChannelsToKey(),
						InSequencer->GetFocusedTickResolution(), Section);

					// Carry over the original key's interp/tangents.
					auto ApplyOriginalTangent = [StartFrame](auto* Channel, const auto& OrigOpt)
					{
						if (!Channel || !OrigOpt.IsSet()) { return; }
						auto Data = Channel->GetData();
						const TArrayView<const FFrameNumber> Times = Data.GetTimes();
						for (int32 K = 0; K < Times.Num(); ++K)
						{
							if (Times[K] == StartFrame)
							{
								auto& V = Data.GetValues()[K];
								const auto& Orig = OrigOpt.GetValue();
								V.InterpMode = Orig.InterpMode;
								V.TangentMode = Orig.TangentMode;
								V.Tangent = Orig.Tangent;
								return;
							}
						}
					};
					for (int32 Index = 0; Index < FloatChannels.Num(); ++Index)
					{
						ApplyOriginalTangent(FloatChannels[Index], InCarriedPair.FloatT.IsValidIndex(Index) ? InCarriedPair.FloatT[Index] : TOptional<FMovieSceneFloatValue>());
					}
					for (int32 Index = 0; Index < DoubleChannels.Num(); ++Index)
					{
						ApplyOriginalTangent(DoubleChannels[Index], InCarriedPair.DoubleT.IsValidIndex(Index) ? InCarriedPair.DoubleT[Index] : TOptional<FMovieSceneDoubleValue>());
					}
				}
			}
		}
		// Otherwise drop a hold key we added (mode 2 only - mode 3 always holds). Skip on the drag's authored start frame,
		// or when the drag-start frame is the boundary's own relocated pair.
		else if (HoldMode != 3 && !Scratch.bDragStartAuthored && !bAtBoundaryPair)
		{
			auto RemoveAt = [](auto* Channel, FFrameNumber Frame)
			{
				if (!Channel) { return; }
				auto Data = Channel->GetData();
				const TArrayView<const FFrameNumber> Times = Data.GetTimes();
				for (int32 K = 0; K < Times.Num(); ++K) { if (Times[K] == Frame) { Data.RemoveKey(K); return; } }
			};
			for (FMovieSceneFloatChannel* Channel : FloatChannels) { RemoveAt(Channel, StartFrame); }
			for (FMovieSceneDoubleChannel* Channel : DoubleChannels) { RemoveAt(Channel, StartFrame); }
		}
	}

	// Re-solve tangents on every channel we rewrote (deferred/boundary re-keys in modes 1/2/3, and the mode 2/3 hold key).
	if (DeferredFrames.Num() > 0 || ((GetSwitchBoundaryOccupiedLandingMode() == 2 || GetSwitchBoundaryOccupiedLandingMode() == 3) && Scratch.DragStartFrame.IsSet()))
	{
		for (FMovieSceneFloatChannel* Channel : FloatChannels) { if (Channel) { Channel->AutoSetTangents(); } }
		for (FMovieSceneDoubleChannel* Channel : DoubleChannels) { if (Channel) { Channel->AutoSetTangents(); } }
	}
}
