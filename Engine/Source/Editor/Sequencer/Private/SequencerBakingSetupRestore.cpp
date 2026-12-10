// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SequencerBakingSetupRestore.h"
#include "Containers/Set.h"
#include "Evaluation/MovieSceneEvaluationTemplateInstance.h"
#include "Evaluation/MovieSceneSequenceHierarchy.h"
#include "ISequencer.h"
#include "MovieScene.h"
#include "MovieScenePossessable.h"
#include "MovieSceneSequence.h"
#include "SequencerLog.h"
#include "SequencerSettings.h"
#include "Templates/Tuple.h"

namespace UE::Sequencer
{
	const TCHAR* CVarName = TEXT("Sequencer.SubsequenceAnimBakeInIsolation");

	static bool bSubSequenceBakingInIsolation = true; //default to false for now will turn it on after more testing
	static FAutoConsoleVariableRef CVarSetIsSequencerBakingInIsolation(
		CVarName,
		bSubSequenceBakingInIsolation,
		TEXT("Automatically Force Evaluate Subsequence In Isolation when Baking")
	);

	/** Whether InSequenceID is InAncestorID or one of the sequences nested inside it */
	static bool IsSequenceWithin(FMovieSceneSequenceID InSequenceID, FMovieSceneSequenceID InAncestorID, const FMovieSceneSequenceHierarchy* InHierarchy)
	{
		while (InSequenceID != InAncestorID)
		{
			const FMovieSceneSequenceHierarchyNode* Node = InHierarchy && InSequenceID != MovieSceneSequenceID::Root ? InHierarchy->FindNode(InSequenceID) : nullptr;
			if (!Node)
			{
				return false;
			}
			InSequenceID = Node->ParentID;
		}
		return true;
	}

	bool FSequencerBakingSetupRestore::IsProxyForSpawnableOutsideFocusedSequence(ISequencer& InSequencer, const FGuid& InBinding)
	{
		const UMovieSceneSequence* FocusedSequence = InSequencer.GetFocusedMovieSceneSequence();
		UMovieScene* MovieScene = FocusedSequence ? FocusedSequence->GetMovieScene() : nullptr;
		if (!MovieScene)
		{
			return false;
		}

		const FMovieSceneSequenceID FocusedSequenceID = InSequencer.GetFocusedTemplateID();
		const FMovieSceneSequenceHierarchy* Hierarchy = InSequencer.GetEvaluationTemplate().GetHierarchy();
		UMovieSceneSequence* RootSequence = InSequencer.GetRootMovieSceneSequence();

		// A proxy can target another proxy in a sequence nested in the focused one that in turn targets a spawnable outside
		// it, so follow the chain. A child possessable only resolves through its parent's objects, even when it is a proxy
		// itself, so follow every parent in the chain too. The visited set stops malformed parent or proxy cycles from
		// hanging the bake.
		struct FPendingBinding
		{
			FMovieSceneSequenceID SequenceID;
			UMovieScene* MovieScene;
			FGuid Binding;
		};
		TArray<FPendingBinding, TInlineAllocator<8>> PendingBindings;
		PendingBindings.Add({ FocusedSequenceID, MovieScene, InBinding });

		using FVisitedBinding = TTuple<FMovieSceneSequenceID, FGuid>;
		TSet<FVisitedBinding, DefaultKeyFuncs<FVisitedBinding>, TInlineSetAllocator<8>> VisitedBindings;
		while (!PendingBindings.IsEmpty())
		{
			const FPendingBinding Pending = PendingBindings.Pop(EAllowShrinking::No);
			if (!Pending.MovieScene || !Pending.Binding.IsValid())
			{
				continue;
			}

			bool bAlreadyVisited = false;
			VisitedBindings.Add(MakeTuple(Pending.SequenceID, Pending.Binding), &bAlreadyVisited);
			if (bAlreadyVisited)
			{
				continue;
			}

			const FMovieScenePossessable* Possessable = Pending.MovieScene->FindPossessable(Pending.Binding);
			if (!Possessable)
			{
				continue;
			}

			if (Possessable->GetParent().IsValid())
			{
				PendingBindings.Add({ Pending.SequenceID, Pending.MovieScene, Possessable->GetParent() });
			}

			const FMovieSceneObjectBindingID& SpawnableBindingID = Possessable->GetSpawnableObjectBindingID();
			if (!SpawnableBindingID.IsValid())
			{
				continue;
			}

			const FMovieSceneSequenceID TargetSequenceID = SpawnableBindingID.ResolveSequenceID(Pending.SequenceID, Hierarchy);
			const UMovieSceneSequence* TargetSequence = TargetSequenceID == MovieSceneSequenceID::Root
				? RootSequence
				: (Hierarchy ? Hierarchy->FindSubSequence(TargetSequenceID) : nullptr);
			if (!TargetSequence)
			{
				continue;
			}
			if (!IsSequenceWithin(TargetSequenceID, FocusedSequenceID, Hierarchy))
			{
				return true;
			}

			PendingBindings.Add({ TargetSequenceID, TargetSequence->GetMovieScene(), SpawnableBindingID.GetGuid() });
		}

		return false;
	}

	FSequencerBakingSetupRestore::FSequencerBakingSetupRestore(TSharedPtr<ISequencer>& SequencerPtr)
		: FSequencerBakingSetupRestore(SequencerPtr, TConstArrayView<FGuid>())
	{
	}

	FSequencerBakingSetupRestore::FSequencerBakingSetupRestore(TSharedPtr<ISequencer>& SequencerPtr, TConstArrayView<FGuid> InBakedBindings)
	{
		if (!SequencerPtr || bSubSequenceBakingInIsolation == false)
		{
			return;
		}
		WeakSequencer = SequencerPtr;
		UMovieSceneSequence* MovieSceneSequence = SequencerPtr->GetFocusedMovieSceneSequence();
		UMovieSceneSequence* RootMovieSceneSequence = SequencerPtr->GetRootMovieSceneSequence();
		if (MovieSceneSequence != RootMovieSceneSequence &&
			SequencerPtr->GetSequencerSettings()->ShouldEvaluateSubSequencesInIsolation() == false)
		{
			for (const FGuid& BakedBinding : InBakedBindings)
			{
				if (IsProxyForSpawnableOutsideFocusedSequence(*SequencerPtr, BakedBinding))
				{
					UE_LOGF(LogSequencer, Log, "Baking without evaluating sub-sequences in isolation: binding %ls proxies a spawnable outside the focused sequence, which only spawns when its owner evaluates.", *BakedBinding.ToString());
					return;
				}
			}

			bRestoreShouldEvaluateSubSequencesInIsolation = false;
			SequencerPtr->GetSequencerSettings()->SetEvaluateSubSequencesInIsolation(true);
		}
	}
	FSequencerBakingSetupRestore::~FSequencerBakingSetupRestore()
	{
		if (WeakSequencer.IsValid() && bRestoreShouldEvaluateSubSequencesInIsolation.IsSet())
		{
			TSharedPtr<ISequencer> SequencerPtr = WeakSequencer.Pin();
			SequencerPtr->GetSequencerSettings()->SetEvaluateSubSequencesInIsolation(false);
		}
	}

} // namespace UE::Sequencer