// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Relevancy/TakeRecorderRelevancyMonitor.h"

#include "Containers/ContainerAllocationPolicies.h"
#include "CoreGlobals.h"
#include "Engine/World.h"
#include "Logging/LogMacros.h"
#include "Misc/AssertionMacros.h"
#include "Relevancy/TakeRecorderRelevancyActiveRuleSet.h"
#include "Relevancy/TakeRecorderRelevancyContext.h"
#include "Relevancy/TakeRecorderRelevancyEvaluator.h"
#include "Relevancy/TakeRecorderRelevancyRuleSet.h"
#include "TakesCoreLog.h"
#include "Templates/UnrealTemplate.h"
#include "Trace/TakesCoreTracing.h"
#include "UObject/Object.h"
#include "UObject/UObjectBaseUtility.h"

namespace UE::TakesCore
{

namespace Private
{

/** Operations one drain may apply beyond twice the number queued when it starts, so callback chains cannot stall a frame indefinitely. */
static constexpr int32 DrainOperationAllowance = 1024;

} // namespace Private

FTakeRecorderRelevancyMonitor::FTakeRecorderRelevancyMonitor(const FTakeRecorderRelevancyMonitorSettings& InSettings)
	: Settings(InSettings)
{
}

FTakeRecorderRelevancyMonitor::~FTakeRecorderRelevancyMonitor()
{
	check(MutationLockDepth == 0 && !bIsUpdating && !bIsDraining);

	State = EState::ShuttingDown;

	TGuardValue<int32> MutationLock(MutationLockDepth, MutationLockDepth + 1);
	for (FActiveRuleSetPtr& RuleSet : ActiveRuleSets)
	{
		RuleSet->Deactivate();
	}
}

void FTakeRecorderRelevancyMonitor::Update()
{
	UE_SCOPED_TAKESCORE_TRACE(FTakeRecorderRelevancyMonitor::Update);
	check(IsInGameThread());
	check(MutationLockDepth == 0);

	if (!ensureMsgf(State == EState::Active, TEXT("Update called on a relevancy monitor that is not active.")))
	{
		return;
	}

	if (!ensureMsgf(!bIsUpdating, TEXT("Update must not be called from a relevancy evaluator or handler.")))
	{
		return;
	}

	TGuardValue<bool> UpdatingGuard(bIsUpdating, true);

	ResetPendingChanges();
	ResolveAbsentCandidates();
	EvaluateCandidates();
	DispatchPendingChanges();

	PendingChanges.Reset();
	PendingIndexByKey.Reset();

	DrainDeferredOperations();
}

void FTakeRecorderRelevancyMonitor::SetOnRelevancyChanged(FOnRelevancyChanged InHandler)
{
	check(IsInGameThread());

	OnRelevancyChanged = MoveTemp(InHandler);
}

void FTakeRecorderRelevancyMonitor::ClearOnRelevancyChanged()
{
	check(IsInGameThread());

	OnRelevancyChanged.Unbind();
}

void FTakeRecorderRelevancyMonitor::VisitEvaluators(TSubclassOf<UTakeRecorderRelevancyEvaluator> InType, FEvaluatorVisitorFuncRef InFunc)
{
	for (FActiveRuleSetPtr& RuleSet : ActiveRuleSets)
	{
		if (RuleSet.IsValid())
		{
			RuleSet->VisitEvaluators(InType, InFunc);
		}
	}
}

bool FTakeRecorderRelevancyMonitor::InitializeRuleSets(UWorld& InWorld, TConstArrayView<FTakeRecorderRelevancyRuleSet> InRuleSets)
{
	UE_SCOPED_TAKESCORE_TRACE(FTakeRecorderRelevancyMonitor::InitializeRuleSets);
	check(IsInGameThread());

	if (!ensureMsgf(State == EState::Uninitialized, TEXT("A relevancy monitor can only be initialized once.")))
	{
		return false;
	}

	// Left before any evaluator state is created, so an evaluator cannot initialize the monitor again or change its candidates.
	State = EState::Initializing;
	World = &InWorld;

	ActiveRuleSets.Reserve(InRuleSets.Num());

	{
		TGuardValue<int32> MutationLock(MutationLockDepth, MutationLockDepth + 1);
		for (const FTakeRecorderRelevancyRuleSet& RuleSet : InRuleSets)
		{
			FActiveRuleSetPtr& ActiveRuleSet = ActiveRuleSets.AddDefaulted_GetRef();
			ActiveRuleSet = MakeUnique<FTakeRecorderRelevancyActiveRuleSet>();
			ActiveRuleSet->Activate(InWorld, RuleSet, Settings.CandidateClasses);

			// A rule set whose evaluators were all skipped, or that could not be found, can still contribute. The first accepts
			// every candidate and the second accepts nothing.
			bHasEvaluators |= ActiveRuleSet->CanContribute();
		}
	}

	State = EState::Active;
	return true;
}

void FTakeRecorderRelevancyMonitor::AddCandidate(UObject& InCandidate)
{
	check(IsInGameThread());

	if (!ensureMsgf(State == EState::Active, TEXT("Candidates can only be added to an active relevancy monitor.")))
	{
		return;
	}

	if (IsMutationDeferred())
	{
		DeferredOperations.Add(FDeferredOperation{ .Type = FDeferredOperation::EType::Add, .CandidateKey = FObjectKey(&InCandidate) });
		return;
	}

	TryAdmit(&InCandidate);
	DrainDeferredOperations();
}

void FTakeRecorderRelevancyMonitor::RemoveCandidate(FObjectKey InCandidateKey, ETakeRecorderRelevancyRemoval InReason)
{
	check(IsInGameThread());

	if (!ensureMsgf(State == EState::Active, TEXT("Candidates can only be removed from an active relevancy monitor.")))
	{
		return;
	}

	const int32* Slot = Slots.FindSlot(InCandidateKey);

	// Applied at once, even when the removal itself must wait, so no later report reaches a removed candidate. A candidate that
	// is already absent keeps its BecameIrrelevant when unregistered again, as that changes nothing and it must still be reported,
	// or reclaimed by an addition queued before this removal.
	const bool bKeepBecameIrrelevant = !Slot && InReason == ETakeRecorderRelevancyRemoval::Unregistered;
	CancelPendingChange(InCandidateKey, bKeepBecameIrrelevant);

	if (Slot)
	{
		Slots.MarkPendingRemoval(*Slot);
	}

	if (InReason == ETakeRecorderRelevancyRemoval::Destroyed)
	{
		AbsentCandidates.Remove(InCandidateKey);
	}

	if (IsMutationDeferred())
	{
		DeferredOperations.Add(FDeferredOperation{
			.Type = FDeferredOperation::EType::Remove,
			.CandidateKey = InCandidateKey,
			.Reason = InReason });
		return;
	}

	ApplyRemoval(InCandidateKey, InReason);
	DrainDeferredOperations();
}

TArray<UObject*> FTakeRecorderRelevancyMonitor::EvaluateInitialCandidates()
{
	UE_SCOPED_TAKESCORE_TRACE(FTakeRecorderRelevancyMonitor::EvaluateInitialCandidates);
	check(IsInGameThread());
	check(MutationLockDepth == 0);

	if (!ensureMsgf(State == EState::Active && !bIsUpdating, TEXT("EvaluateInitialCandidates called on a relevancy monitor that is not active, or from an evaluator or handler.")))
	{
		return {};
	}

	TGuardValue<bool> UpdatingGuard(bIsUpdating, true);

	ResetPendingChanges();
	EvaluateCandidates();

	TArray<UObject*> RelevantCandidates;
	RelevantCandidates.Reserve(PendingChanges.Num());
	for (const FRelevancyChange& Change : PendingChanges)
	{
		UObject* Candidate = Change.CandidateKey.ResolveObjectPtr();
		if (Change.bCancelled || Change.ChangeType != ERelevancyChangeType::BecameRelevant || !::IsValid(Candidate))
		{
			continue;
		}

		RelevantCandidates.Add(Candidate);
		if (const int32* Slot = Slots.FindSlot(Change.CandidateKey))
		{
			Slots.SetDeliveredRelevant(*Slot, true);
		}
	}

	PendingChanges.Reset();
	PendingIndexByKey.Reset();

	return RelevantCandidates;
}

void FTakeRecorderRelevancyMonitor::ForEachRelevantCandidate(TFunctionRef<void(UObject&)> InFunc) const
{
	// Copied first, as InFunc may add or remove candidates, which moves candidates between slots.
	TArray<FObjectKey, TInlineAllocator<32>> RelevantKeys;
	for (TConstSetBitIterator<> It(Slots.GetPreviousRelevantMask()); It; ++It)
	{
		RelevantKeys.Add(Slots.GetKey(It.GetIndex()));
	}

	for (const FObjectKey& RelevantKey : RelevantKeys)
	{
		const int32* Slot = Slots.FindSlot(RelevantKey);
		if (!Slot || Slots.IsPendingRemoval(*Slot))
		{
			continue;
		}

		if (UObject* Candidate = RelevantKey.ResolveObjectPtr())
		{
			InFunc(*Candidate);
		}
	}
}

bool FTakeRecorderRelevancyMonitor::IsMutationDeferred() const
{
	return MutationLockDepth > 0 || bIsDraining || !DeferredOperations.IsEmpty();
}

void FTakeRecorderRelevancyMonitor::TryAdmit(UObject* InCandidate)
{
	check(MutationLockDepth == 0);

	if (!::IsValid(InCandidate) || InCandidate->GetWorld() != World.Get())
	{
		return;
	}

	const FObjectKey CandidateKey(InCandidate);
	if (Slots.Contains(CandidateKey))
	{
		return;
	}

	// With no evaluators anywhere, every candidate is admitted and Settings decides whether it is relevant.
	bool bIsAdmitted = !bHasEvaluators;
	TArray<bool, TInlineAllocator<8>> AdmittedByRuleSet;
	AdmittedByRuleSet.Init(false, ActiveRuleSets.Num());
	if (bHasEvaluators)
	{
		TGuardValue<int32> MutationLock(MutationLockDepth, MutationLockDepth + 1);

		const FTakeRecorderRelevancyContext Context{ .TargetObject = InCandidate };
		for (int32 RuleSetIndex = 0; RuleSetIndex < ActiveRuleSets.Num(); ++RuleSetIndex)
		{
			const FActiveRuleSetPtr& RuleSet = ActiveRuleSets[RuleSetIndex];
			if (!RuleSet->AreAllEvaluatorsValid())
			{
				ReportMissingEvaluator();
				continue;
			}

			AdmittedByRuleSet[RuleSetIndex] = RuleSet->IsAdmitted(Context);
			bIsAdmitted |= AdmittedByRuleSet[RuleSetIndex];
		}
	}

	if (!bIsAdmitted)
	{
		return;
	}

	const bool bIsReturningRelevant = ReclaimAbsence(CandidateKey);

	const int32 NewSlot = Slots.Add(CandidateKey, bIsReturningRelevant);

	// Grow the per-slot scratch with the candidate capacity so evaluation does not allocate. The transition scratch also depends on
	// the absent candidates, so it is reserved at the start of each update instead.
	if (SlotsToRemove.Max() < Slots.Num())
	{
		SlotsToRemove.Reserve(Slots.Max());
		WorkingRelevantMask.Reserve(Slots.Max());
		for (FActiveRuleSetPtr& RuleSet : ActiveRuleSets)
		{
			RuleSet->ReserveCandidates(Slots.Max());
		}
	}

	// Every rule set is told, admitting or not, so the per-slot state of its evaluators stays aligned with the slots.
	TGuardValue<int32> MutationLock(MutationLockDepth, MutationLockDepth + 1);
	for (int32 RuleSetIndex = 0; RuleSetIndex < ActiveRuleSets.Num(); ++RuleSetIndex)
	{
		ActiveRuleSets[RuleSetIndex]->OnCandidateAdded(NewSlot, *InCandidate, AdmittedByRuleSet[RuleSetIndex], bIsReturningRelevant);
	}
}

void FTakeRecorderRelevancyMonitor::ApplyRemoval(FObjectKey InCandidateKey, ETakeRecorderRelevancyRemoval InReason)
{
	if (InReason == ETakeRecorderRelevancyRemoval::Destroyed)
	{
		AbsentCandidates.Remove(InCandidateKey);
	}

	const int32* FoundSlot = Slots.FindSlot(InCandidateKey);
	if (!FoundSlot)
	{
		return;
	}

	// Read when the removal is applied rather than requested, as an addition queued before it may have returned the candidate.
	// Any transition reported in between was cancelled when the removal was requested.
	const int32 Slot = *FoundSlot;
	if (InReason == ETakeRecorderRelevancyRemoval::Unregistered
		&& Slots.WasDeliveredRelevant(Slot)
		&& Settings.Mode == ETakeRecorderRelevancyMode::EveryChange)
	{
		AbsentCandidates.Add(InCandidateKey);
	}

	RemoveSlot(Slot);
}

void FTakeRecorderRelevancyMonitor::RemoveSlot(int32 InSlot)
{
	check(MutationLockDepth == 0);

	const int32 MovedFromSlot = Slots.RemoveAtSwap(InSlot);

	TGuardValue<int32> MutationLock(MutationLockDepth, MutationLockDepth + 1);
	for (FActiveRuleSetPtr& RuleSet : ActiveRuleSets)
	{
		RuleSet->OnCandidateRemovedSwap(InSlot, MovedFromSlot);
	}
}

bool FTakeRecorderRelevancyMonitor::ReclaimAbsence(FObjectKey InCandidateKey)
{
	if (AbsentCandidates.Remove(InCandidateKey) > 0)
	{
		return true;
	}

	// The absence may already have been turned into a report this update; returning before it is reported cancels it.
	if (const int32* ChangeIndex = PendingIndexByKey.Find(InCandidateKey))
	{
		FRelevancyChange& Change = PendingChanges[*ChangeIndex];
		if (Change.ChangeType == ERelevancyChangeType::BecameIrrelevant && !Change.bCancelled && !Change.bDelivered)
		{
			Change.bCancelled = true;
			return true;
		}
	}

	return false;
}

void FTakeRecorderRelevancyMonitor::ResetPendingChanges()
{
	PendingChanges.Reset();
	PendingIndexByKey.Reset();

	// An update reports at most one transition per candidate and one per absent candidate, and these never overlap.
	const int32 MaxChanges = Slots.Num() + AbsentCandidates.Num();
	PendingChanges.Reserve(MaxChanges);
	PendingIndexByKey.Reserve(MaxChanges);
}

void FTakeRecorderRelevancyMonitor::AddPendingChange(FObjectKey InCandidateKey, ERelevancyChangeType InChangeType)
{
	const int32 ChangeIndex = PendingChanges.Add(FRelevancyChange{ .CandidateKey = InCandidateKey, .ChangeType = InChangeType });
	PendingIndexByKey.Add(InCandidateKey, ChangeIndex);
}

void FTakeRecorderRelevancyMonitor::CancelPendingChange(FObjectKey InCandidateKey, bool bInKeepBecameIrrelevant)
{
	if (const int32* ChangeIndex = PendingIndexByKey.Find(InCandidateKey))
	{
		FRelevancyChange& Change = PendingChanges[*ChangeIndex];
		const bool bKeep = bInKeepBecameIrrelevant && Change.ChangeType == ERelevancyChangeType::BecameIrrelevant;
		if (!Change.bDelivered && !bKeep)
		{
			Change.bCancelled = true;
		}
	}
}

void FTakeRecorderRelevancyMonitor::ResolveAbsentCandidates()
{
	for (const FObjectKey& AbsentCandidateKey : AbsentCandidates)
	{
		AddPendingChange(AbsentCandidateKey, ERelevancyChangeType::BecameIrrelevant);
	}

	AbsentCandidates.Reset();
}

void FTakeRecorderRelevancyMonitor::EvaluateCandidates()
{
	UE_SCOPED_TAKESCORE_TRACE(FTakeRecorderRelevancyMonitor::EvaluateCandidates);
	UWorld* MonitorWorld = World.Get();
	if (!MonitorWorld)
	{
		return;
	}

	// Backwards, so swapping the last candidate into a removed slot never skips a candidate. Also catches any candidate
	// destroyed without a removal notification.
	for (int32 Slot = Slots.Num() - 1; Slot >= 0; --Slot)
	{
		UObject* Candidate = Slots.GetKey(Slot).ResolveObjectPtr();
		if (!::IsValid(Candidate))
		{
			RemoveSlot(Slot);
			continue;
		}

		Slots.SetResolvedObject(Slot, Candidate);
	}

	const int32 NumCandidates = Slots.Num();
	if (NumCandidates == 0)
	{
		DrainDeferredOperations();
		return;
	}

	WorkingRelevantMask.Init(!bHasEvaluators && Settings.bRelevantWhenNoEvaluators, NumCandidates);
	for (TConstSetBitIterator<> It(Slots.GetPendingRemovalMask()); It; ++It)
	{
		WorkingRelevantMask[It.GetIndex()] = false;
	}

	if (bHasEvaluators)
	{
		TGuardValue<int32> MutationLock(MutationLockDepth, MutationLockDepth + 1);

		// Every rule set evaluates every admitted candidate, even one an earlier rule set already accepted, so each keeps its own previous result.
		for (FActiveRuleSetPtr& RuleSet : ActiveRuleSets)
		{
			if (!RuleSet->Evaluate(*MonitorWorld, Slots.GetResolvedObjects(), Slots.GetPendingRemovalMask()))
			{
				ReportMissingEvaluator();
			}

			WorkingRelevantMask.CombineWithBitwiseOR(RuleSet->GetRelevantMask(), EBitwiseOperatorFlags::MaintainSize);
		}
	}

	SlotsToRemove.Reset();
	for (int32 Slot = 0; Slot < NumCandidates; ++Slot)
	{
		if (Slots.IsPendingRemoval(Slot))
		{
			continue;
		}

		const bool bIsRelevant = WorkingRelevantMask[Slot];
		if (bIsRelevant == Slots.WasPreviouslyRelevant(Slot))
		{
			continue;
		}

		// Written per changed bit, as assigning the whole mask would reallocate it.
		Slots.SetPreviouslyRelevant(Slot, bIsRelevant);

		const ERelevancyChangeType ChangeType = bIsRelevant ? ERelevancyChangeType::BecameRelevant : ERelevancyChangeType::BecameIrrelevant;
		AddPendingChange(Slots.GetKey(Slot), ChangeType);

		if (Settings.Mode == ETakeRecorderRelevancyMode::FirstChange && bIsRelevant)
		{
			SlotsToRemove.Add(Slot);
		}
	}

	// Descending, so each removal only moves a candidate that is not itself pending removal. Retiring a slot keeps its
	// pending BecameRelevant, unlike RemoveCandidate.
	for (int32 Index = SlotsToRemove.Num() - 1; Index >= 0; --Index)
	{
		RemoveSlot(SlotsToRemove[Index]);
	}

	DrainDeferredOperations();
}

void FTakeRecorderRelevancyMonitor::DispatchPendingChanges()
{
	UE_SCOPED_TAKESCORE_TRACE(FTakeRecorderRelevancyMonitor::DispatchPendingChanges);
	TGuardValue<int32> MutationLock(MutationLockDepth, MutationLockDepth + 1);

	// Handlers cannot add transitions, only cancel them, so the count is fixed.
	const int32 NumChanges = PendingChanges.Num();
	for (int32 ChangeIndex = 0; ChangeIndex < NumChanges; ++ChangeIndex)
	{
		FRelevancyChange& Change = PendingChanges[ChangeIndex];
		if (Change.bCancelled)
		{
			continue;
		}

		UObject* Candidate = Change.CandidateKey.ResolveObjectPtr();
		const bool bIsCandidateValid = ::IsValid(Candidate);
		const bool bBecameRelevant = Change.ChangeType == ERelevancyChangeType::BecameRelevant;
		if (bBecameRelevant && !bIsCandidateValid)
		{
			continue;
		}

		// Recorded before the handler runs, so a removal it requests sees the reported state.
		Change.bDelivered = true;
		if (const int32* Slot = Slots.FindSlot(Change.CandidateKey))
		{
			Slots.SetDeliveredRelevant(*Slot, bBecameRelevant);
		}

		const FObjectKey CandidateKey = Change.CandidateKey;
		const ERelevancyChangeType ChangeType = Change.ChangeType;
		OnRelevancyChanged.ExecuteIfBound(CandidateKey, bIsCandidateValid ? Candidate : nullptr, ChangeType);
	}
}

void FTakeRecorderRelevancyMonitor::DrainDeferredOperations()
{
	if (bIsDraining || MutationLockDepth > 0 || DeferredOperations.IsEmpty())
	{
		return;
	}

	UE_SCOPED_TAKESCORE_TRACE(FTakeRecorderRelevancyMonitor::DrainDeferredOperations);

	TGuardValue<bool> DrainingGuard(bIsDraining, true);

	const int32 MaxOperations = 2 * DeferredOperations.Num() + Private::DrainOperationAllowance;
	int32 NumApplied = 0;
	while (NumApplied < DeferredOperations.Num())
	{
		if (NumApplied == MaxOperations)
		{
			if (!bReportedDrainLimit)
			{
				bReportedDrainLimit = true;
				UE_LOGF(LogTakesCore, Warning, "Relevancy collection: %d queued candidate changes were left for a later update. Relevancy evaluators or handlers may be adding and removing candidates in a loop.", DeferredOperations.Num() - NumApplied);
				ensureMsgf(false, TEXT("Relevancy collection reached its limit of queued candidate changes."));
			}

			break;
		}

		// Copied, because applying it can append to DeferredOperations.
		const FDeferredOperation Operation = DeferredOperations[NumApplied];
		++NumApplied;

		if (Operation.Type == FDeferredOperation::EType::Add)
		{
			TryAdmit(Operation.CandidateKey.ResolveObjectPtr());
		}
		else
		{
			ApplyRemoval(Operation.CandidateKey, Operation.Reason);
		}
	}

	DeferredOperations.RemoveAt(0, NumApplied, EAllowShrinking::No);
}

void FTakeRecorderRelevancyMonitor::ReportMissingEvaluator()
{
	if (!bReportedMissingEvaluator)
	{
		bReportedMissingEvaluator = true;
		UE_LOGF(LogTakesCore, Warning, "A relevancy evaluator was destroyed while its monitor was active. No candidate is relevant to that evaluator's rule set from now on.");
	}
}

int32 FTakeRecorderRelevancyMonitor::FCandidateSlots::Add(FObjectKey InKey, bool bInIsRelevant)
{
	const int32 NewSlot = Keys.Add(InKey);
	ResolvedObjects.Add(nullptr);
	PreviousRelevantMask.Add(bInIsRelevant);
	DeliveredRelevantMask.Add(bInIsRelevant);
	PendingRemovalMask.Add(false);
	SlotByKey.Add(InKey, NewSlot);

	CheckIntegrity();

	return NewSlot;
}

int32 FTakeRecorderRelevancyMonitor::FCandidateSlots::RemoveAtSwap(int32 InSlot)
{
	check(Keys.IsValidIndex(InSlot));

	const int32 LastSlot = Keys.Num() - 1;

	SlotByKey.Remove(Keys[InSlot]);
	if (InSlot != LastSlot)
	{
		SlotByKey.Add(Keys[LastSlot], InSlot);
	}

	Keys.RemoveAtSwap(InSlot, EAllowShrinking::No);
	ResolvedObjects.RemoveAtSwap(InSlot, EAllowShrinking::No);
	PreviousRelevantMask.RemoveAtSwap(InSlot);
	DeliveredRelevantMask.RemoveAtSwap(InSlot);
	PendingRemovalMask.RemoveAtSwap(InSlot);

	CheckIntegrity();

	return InSlot != LastSlot ? LastSlot : INDEX_NONE;
}

void FTakeRecorderRelevancyMonitor::FCandidateSlots::CheckIntegrity() const
{
	const int32 NumCandidates = Keys.Num();
	check(ResolvedObjects.Num() == NumCandidates);
	check(PreviousRelevantMask.Num() == NumCandidates);
	check(DeliveredRelevantMask.Num() == NumCandidates);
	check(PendingRemovalMask.Num() == NumCandidates);
	check(SlotByKey.Num() == NumCandidates);
}

} // namespace UE::TakesCore
