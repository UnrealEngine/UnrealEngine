// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Relevancy/TakeRecorderRelevancyActiveRuleSet.h"

#include "Containers/ArrayView.h"
#include "Engine/World.h"
#include "Logging/LogMacros.h"
#include "Misc/AssertionMacros.h"
#include "Relevancy/TakeRecorderRelevancyBatch.h"
#include "Relevancy/TakeRecorderRelevancyContext.h"
#include "Relevancy/TakeRecorderRelevancyCoverage.h"
#include "Relevancy/TakeRecorderRelevancyEvaluator.h"
#include "Relevancy/TakeRecorderRelevancyRuleSet.h"
#include "TakesCoreLog.h"
#include "Templates/Casts.h"
#include "Templates/UnrealTemplate.h"
#include "Trace/TakesCoreTracing.h"
#include "UObject/Class.h"
#include "UObject/Object.h"
#include "UObject/UObjectBaseUtility.h"
#include "UObject/UObjectGlobals.h"

namespace UE::TakesCore
{

namespace Private
{

/** @return True if InObject is of any of InClasses. Empty means UObject, so always true. */
static bool IsOfAnyClass(const UObject& InObject, TConstArrayView<const UClass*> InClasses)
{
	if (InClasses.IsEmpty())
	{
		return true;
	}

	for (const UClass* Class : InClasses)
	{
		if (Class && InObject.IsA(Class))
		{
			return true;
		}
	}

	return false;
}

/** Clears the bit of every candidate in InPendingRemovalMask, so it is not handed to an evaluator. */
static void ClearPendingRemovals(TBitArray<>& InOutRelevant, const TBitArray<>& InPendingRemovalMask)
{
	for (TConstSetBitIterator<> It(InPendingRemovalMask); It; ++It)
	{
		InOutRelevant[It.GetIndex()] = false;
	}
}

} // namespace Private

FTakeRecorderRelevancyActiveRuleSet::~FTakeRecorderRelevancyActiveRuleSet()
{
	Deactivate();
}

void FTakeRecorderRelevancyActiveRuleSet::Activate(UWorld& InWorld, const FTakeRecorderRelevancyRuleSet& InRuleSet, TConstArrayView<const UClass*> InCandidateClasses)
{
	UE_SCOPED_TAKESCORE_TRACE(FTakeRecorderRelevancyActiveRuleSet::Activate);
	checkf(!bAnyEvaluatorValid && !bUnresolved && Evaluators.IsEmpty() && AdmittedMask.IsEmpty(), TEXT("A relevancy rule set must be deactivated before it is activated again."));
#if WITH_EDITOR
	check(!ObjectsReplacedHandle.IsValid());
#endif // WITH_EDITOR

	World = &InWorld;
	CandidateClasses = InCandidateClasses;
	bUnresolved = InRuleSet.bUnresolved;

#if WITH_EDITOR
	ObjectsReplacedHandle = FCoreUObjectDelegates::OnObjectsReplaced.AddRaw(this, &FTakeRecorderRelevancyActiveRuleSet::HandleObjectsReplaced);
#endif // WITH_EDITOR

	for (UTakeRecorderRelevancyEvaluator* Evaluator : InRuleSet.Evaluators)
	{
		if (!::IsValid(Evaluator))
		{
			continue;
		}

		bAnyEvaluatorValid = true;

		TArray<const UClass*> EvaluatorClasses;
		GetEvaluatorCandidateClasses(*Evaluator, EvaluatorClasses);
		const ETakeRecorderRelevancyCoverage Coverage = GetCoverage(InCandidateClasses, EvaluatorClasses);
		if (Coverage == ETakeRecorderRelevancyCoverage::None)
		{
			UE_LOGF(LogTakesCore, Log, "Relevancy evaluator '%ls' cannot judge any candidate of this monitor, so it is skipped and every candidate passes it.", *Evaluator->GetPathName());
			continue;
		}

		const int32 EvaluatorIndex = Evaluators.Num();
		FEvaluatorEntry& Entry = Evaluators.AddDefaulted_GetRef();
		Entry.Evaluator = Evaluator;
		Entry.State = Evaluator->CreateState(InWorld);
		if (Coverage == ETakeRecorderRelevancyCoverage::Some)
		{
			Entry.PartialClasses = MoveTemp(EvaluatorClasses);
		}

		if (Evaluator->GetEvaluationPhase() == ETakeRecorderRelevancyEvaluationPhase::OnAdmission)
		{
			AdmissionIndices.Add(EvaluatorIndex);
		}
		else
		{
			UpdateIndices.Add(EvaluatorIndex);
		}
	}

	// Read once, as a Blueprint evaluator computes its priority in script. Stable, so evaluators of equal priority run in authored order.
	TArray<int32> Priorities;
	Priorities.SetNumUninitialized(Evaluators.Num());
	for (int32 EvaluatorIndex = 0; EvaluatorIndex < Evaluators.Num(); ++EvaluatorIndex)
	{
		Priorities[EvaluatorIndex] = Evaluators[EvaluatorIndex].Evaluator->GetPriority();
	}

	UpdateIndices.StableSort([&Priorities](int32 InLhs, int32 InRhs)
		{
			return Priorities[InLhs] > Priorities[InRhs];
		});
}

void FTakeRecorderRelevancyActiveRuleSet::Deactivate()
{
#if WITH_EDITOR
	if (ObjectsReplacedHandle.IsValid())
	{
		FCoreUObjectDelegates::OnObjectsReplaced.Remove(ObjectsReplacedHandle);
		ObjectsReplacedHandle.Reset();
	}

	bAnyNeedsCandidateResync = false;
	RetiredStates.Empty();
#endif // WITH_EDITOR

	Evaluators.Reset();
	AdmissionIndices.Reset();
	UpdateIndices.Reset();
	CandidateClasses.Reset();
	World.Reset();
	AdmittedMask.Empty();
	PreviousRelevantMask.Empty();
	WorkingRelevantMask.Empty();
	PartialRelevantMask.Empty();
	bAnyEvaluatorValid = false;
	bUnresolved = false;
}

bool FTakeRecorderRelevancyActiveRuleSet::AreAllEvaluatorsValid() const
{
	for (const FEvaluatorEntry& Entry : Evaluators)
	{
		if (!Entry.Evaluator.IsValid())
		{
			return false;
		}
	}

	return true;
}

bool FTakeRecorderRelevancyActiveRuleSet::IsAdmitted(const FTakeRecorderRelevancyContext& InContext) const
{
	if (!bAnyEvaluatorValid)
	{
		return false;
	}

	FTakeRecorderRelevancyContext Context = InContext;
	Context.World = World.Get();
	for (const int32 EvaluatorIndex : AdmissionIndices)
	{
		const FEvaluatorEntry& Entry = Evaluators[EvaluatorIndex];
		if (!Entry.PartialClasses.IsEmpty() && InContext.TargetObject && !Private::IsOfAnyClass(*InContext.TargetObject, Entry.PartialClasses))
		{
			continue;
		}

		const UTakeRecorderRelevancyEvaluator* Evaluator = Entry.Evaluator.Get();
		Context.State = Entry.State.Get();
		if (!Evaluator || !Evaluator->IsRelevant(Context))
		{
			return false;
		}
	}

	return true;
}

void FTakeRecorderRelevancyActiveRuleSet::OnCandidateAdded(int32 InSlot, UObject& InCandidate, bool bInAdmitted, bool bInWasRelevant)
{
	check(InSlot == AdmittedMask.Num());
	check(InSlot == PreviousRelevantMask.Num());

	AdmittedMask.Add(bInAdmitted);
	PreviousRelevantMask.Add(bInAdmitted && bInWasRelevant);

	for (int32 EvaluatorIndex = 0; EvaluatorIndex < Evaluators.Num(); ++EvaluatorIndex)
	{
		FEvaluatorEntry& Entry = Evaluators[EvaluatorIndex];

#if WITH_EDITOR
		// Resynced with every candidate, this one included, at the next evaluation.
		if (Entry.bNeedsCandidateResync)
		{
			continue;
		}
#endif // WITH_EDITOR

		if (!Entry.PartialClasses.IsEmpty())
		{
			Entry.JudgedMask.Add(Private::IsOfAnyClass(InCandidate, Entry.PartialClasses));
		}

		if (const UTakeRecorderRelevancyEvaluator* Evaluator = Entry.Evaluator.Get())
		{
			Evaluator->OnCandidateAdded(Entry.State.Get(), InSlot, InCandidate);
		}
	}
}

void FTakeRecorderRelevancyActiveRuleSet::OnCandidateRemovedSwap(int32 InRemovedSlot, int32 InMovedFromSlot)
{
	AdmittedMask.RemoveAtSwap(InRemovedSlot);
	PreviousRelevantMask.RemoveAtSwap(InRemovedSlot);

	for (int32 EvaluatorIndex = 0; EvaluatorIndex < Evaluators.Num(); ++EvaluatorIndex)
	{
		FEvaluatorEntry& Entry = Evaluators[EvaluatorIndex];

#if WITH_EDITOR
		if (Entry.bNeedsCandidateResync)
		{
			continue;
		}
#endif // WITH_EDITOR

		if (!Entry.PartialClasses.IsEmpty())
		{
			Entry.JudgedMask.RemoveAtSwap(InRemovedSlot);
		}

		if (const UTakeRecorderRelevancyEvaluator* Evaluator = Entry.Evaluator.Get())
		{
			Evaluator->OnCandidateRemovedSwap(Entry.State.Get(), InRemovedSlot, InMovedFromSlot);
		}
	}
}

void FTakeRecorderRelevancyActiveRuleSet::ReserveCandidates(int32 InNumCandidates)
{
	WorkingRelevantMask.Reserve(InNumCandidates);
	PartialRelevantMask.Reserve(InNumCandidates);
	for (FEvaluatorEntry& Entry : Evaluators)
	{
		if (!Entry.PartialClasses.IsEmpty())
		{
			Entry.JudgedMask.Reserve(InNumCandidates);
		}
	}
}

bool FTakeRecorderRelevancyActiveRuleSet::Evaluate(UWorld& InWorld, TConstArrayView<UObject*> InObjects, const TBitArray<>& InPendingRemovalMask)
{
	UE_SCOPED_TAKESCORE_TRACE(FTakeRecorderRelevancyActiveRuleSet::Evaluate);
	const int32 NumCandidates = InObjects.Num();
	check(AdmittedMask.Num() == NumCandidates);
	check(PreviousRelevantMask.Num() == NumCandidates);
	check(InPendingRemovalMask.Num() == NumCandidates);

	WorkingRelevantMask.Init(false, NumCandidates);
	if (!bAnyEvaluatorValid)
	{
		return true;
	}

#if WITH_EDITOR
	// No evaluator call is in progress when an evaluation starts, so no call can still be using a retired state.
	RetiredStates.Reset();

	if (bAnyNeedsCandidateResync)
	{
		ResyncReplacedEvaluators(InObjects);
	}
#endif // WITH_EDITOR

	bool bEvaluatorsIntact = AreAllEvaluatorsValid();
	if (bEvaluatorsIntact)
	{
		WorkingRelevantMask.CombineWithBitwiseOR(AdmittedMask, EBitwiseOperatorFlags::MaintainSize);
		Private::ClearPendingRemovals(WorkingRelevantMask, InPendingRemovalMask);

		FTakeRecorderRelevancyBatch Batch{ .World = &InWorld, .Objects = InObjects, .PreviouslyRelevant = &PreviousRelevantMask };
		for (const int32 EvaluatorIndex : UpdateIndices)
		{
			if (WorkingRelevantMask.Find(true) == INDEX_NONE)
			{
				break;
			}

			const FEvaluatorEntry& Entry = Evaluators[EvaluatorIndex];
			const UTakeRecorderRelevancyEvaluator* Evaluator = Entry.Evaluator.Get();
			if (!Evaluator)
			{
				bEvaluatorsIntact = false;
				WorkingRelevantMask.Init(false, NumCandidates);
				break;
			}

#if WITH_EDITOR
			// Replaced during this evaluation, so its state holds no candidates yet. Every candidate passes it until it is resynced.
			if (Entry.bNeedsCandidateResync)
			{
				continue;
			}
#endif // WITH_EDITOR

			Batch.State = Entry.State.Get();
			UE_SCOPED_TAKESCORE_TRACE_TEXT(Evaluator->GetClass()->GetFName());
			if (Entry.PartialClasses.IsEmpty())
			{
				Evaluator->Evaluate(Batch, WorkingRelevantMask);
			}
			else
			{
				// Only candidates the evaluator judges are handed to it. The rest keep their bit.
				const TBitArray<>& JudgedMask = Entry.JudgedMask;
				PartialRelevantMask.Init(false, NumCandidates);
				PartialRelevantMask.CombineWithBitwiseOR(WorkingRelevantMask, EBitwiseOperatorFlags::MaintainSize);
				PartialRelevantMask.CombineWithBitwiseAND(JudgedMask, EBitwiseOperatorFlags::MaintainSize);
				Evaluator->Evaluate(Batch, PartialRelevantMask);

				for (TConstSetBitIterator<> It(JudgedMask); It; ++It)
				{
					const int32 Slot = It.GetIndex();
					if (WorkingRelevantMask[Slot] && !PartialRelevantMask[Slot])
					{
						WorkingRelevantMask[Slot] = false;
					}
				}
			}

			// The evaluator may have requested removals, which the monitor marks at once, so later evaluators skip them.
			Private::ClearPendingRemovals(WorkingRelevantMask, InPendingRemovalMask);
		}
	}

	// Written per changed bit, as assigning the whole mask would reallocate it.
	for (int32 Slot = 0; Slot < NumCandidates; ++Slot)
	{
		if (PreviousRelevantMask[Slot] != WorkingRelevantMask[Slot])
		{
			PreviousRelevantMask[Slot] = WorkingRelevantMask[Slot];
		}
	}

	return bEvaluatorsIntact;
}

#if WITH_EDITOR
void FTakeRecorderRelevancyActiveRuleSet::HandleObjectsReplaced(const TMap<UObject*, UObject*>& InReplacementMap)
{
	UE_SCOPED_TAKESCORE_TRACE(FTakeRecorderRelevancyActiveRuleSet::HandleObjectsReplaced);
	UWorld* ActiveWorld = World.Get();
	if (!ActiveWorld)
	{
		return;
	}

	for (int32 EvaluatorIndex = 0; EvaluatorIndex < Evaluators.Num(); ++EvaluatorIndex)
	{
		FEvaluatorEntry& Entry = Evaluators[EvaluatorIndex];

		// The replaced instance is already marked for destruction, so it is looked up even if pending kill.
		UObject* const* Replacement = InReplacementMap.Find(Entry.Evaluator.Get(true));
		UTakeRecorderRelevancyEvaluator* NewEvaluator = Replacement ? Cast<UTakeRecorderRelevancyEvaluator>(*Replacement) : nullptr;
		if (!NewEvaluator)
		{
			continue;
		}

		// The new class may judge other classes. One that now judges none is given classes that match nothing, so every candidate
		// passes it. Its evaluation phase and priority apply from the next take.
		TArray<const UClass*> EvaluatorClasses;
		GetEvaluatorCandidateClasses(*NewEvaluator, EvaluatorClasses);
		const ETakeRecorderRelevancyCoverage Coverage = GetCoverage(CandidateClasses, EvaluatorClasses);

		Entry.Evaluator = NewEvaluator;
		if (Entry.State)
		{
			RetiredStates.Add(MoveTemp(Entry.State));
		}
		Entry.State = NewEvaluator->CreateState(*ActiveWorld);
		Entry.PartialClasses = Coverage == ETakeRecorderRelevancyCoverage::All ? TArray<const UClass*>() : MoveTemp(EvaluatorClasses);
		Entry.JudgedMask.Reset();
		Entry.bNeedsCandidateResync = true;
		++Entry.ReplacementSerial;
		bAnyNeedsCandidateResync = true;
	}
}

void FTakeRecorderRelevancyActiveRuleSet::ResyncReplacedEvaluators(TConstArrayView<UObject*> InObjects)
{
	UE_SCOPED_TAKESCORE_TRACE(FTakeRecorderRelevancyActiveRuleSet::ResyncReplacedEvaluators);
	// Cleared first, so an evaluator replaced again during the loop is resynced at the next evaluation.
	bAnyNeedsCandidateResync = false;

	for (int32 EvaluatorIndex = 0; EvaluatorIndex < Evaluators.Num(); ++EvaluatorIndex)
	{
		FEvaluatorEntry& Entry = Evaluators[EvaluatorIndex];
		if (!Entry.bNeedsCandidateResync)
		{
			continue;
		}

		const UTakeRecorderRelevancyEvaluator* Evaluator = Entry.Evaluator.Get();
		const uint32 ReplacementSerial = Entry.ReplacementSerial;
		bool bReplacedDuringResync = false;
		for (int32 Slot = 0; Slot < InObjects.Num(); ++Slot)
		{
			if (!Entry.PartialClasses.IsEmpty())
			{
				Entry.JudgedMask.Add(Private::IsOfAnyClass(*InObjects[Slot], Entry.PartialClasses));
			}

			if (Evaluator)
			{
				Evaluator->OnCandidateAdded(Entry.State.Get(), Slot, *InObjects[Slot]);

				// Replaced by the call, which reset its per-slot data and flagged it again, so it is rebuilt at the next evaluation.
				if (Entry.ReplacementSerial != ReplacementSerial)
				{
					bReplacedDuringResync = true;
					break;
				}
			}
		}

		if (!bReplacedDuringResync)
		{
			Entry.bNeedsCandidateResync = false;
		}
	}
}
#endif // WITH_EDITOR

void FTakeRecorderRelevancyActiveRuleSet::VisitEvaluators(TSubclassOf<UTakeRecorderRelevancyEvaluator> InType, FEvaluatorVisitorFunc InFunc)
{
	if (!InType)
	{
		return;
	}

	for (FEvaluatorEntry& Entry : Evaluators)
	{
		if (UTakeRecorderRelevancyEvaluator* Evaluator = Entry.Evaluator.Get();
			Evaluator && Evaluator->IsA(InType))
		{
			InFunc(Evaluator);
		}
	}
}

} // namespace UE::TakesCore
