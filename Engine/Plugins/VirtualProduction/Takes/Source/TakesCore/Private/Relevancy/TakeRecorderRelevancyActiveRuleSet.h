// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/BitArray.h"
#include "Containers/Map.h"
#include "CoreTypes.h"
#include "Delegates/IDelegateInstance.h"
#include "Misc/CoreMiscDefines.h"
#include "Relevancy/TakeRecorderRelevancyEvaluatorState.h"
#include "Templates/Function.h"
#include "Templates/SubclassOf.h"
#include "Templates/UniquePtr.h"
#include "UObject/WeakObjectPtrTemplates.h"

class UClass;
class UObject;
class UTakeRecorderRelevancyEvaluator;
class UWorld;
struct FTakeRecorderRelevancyContext;
struct FTakeRecorderRelevancyRuleSet;

namespace UE::TakesCore
{

/**
 * The evaluators of one rule set, running for one monitor. A candidate is relevant to the rule set only if it was admitted by every
 * OnAdmission evaluator and is accepted by every PerUpdate evaluator. A monitor combines its rule sets with OR.
 *
 * It is built from a FTakeRecorderRelevancyRuleSet by Activate, which takes what it needs and keeps no reference to the rule set.
 * A rule set does not own candidates. The monitor owns the candidate slots and forwards every slot change here, so the
 * per-slot state below and the evaluators' per-slot state stay aligned with the monitor's slots. Game thread only. Calls
 * into evaluators are made while the monitor holds its mutation lock. Experimental.
 *
 * Its evaluators and what each one judges are fixed by Activate for the life of the monitor that owns it. The only
 * exception is in the editor, where an evaluator replaced by a Blueprint recompile is swapped for its new instance and resynced.
 */
class UE_EXPERIMENTAL(6.0, "Take Recorder Relevancy is experimental and may change in a future release.") FTakeRecorderRelevancyActiveRuleSet
{
public:
	/** Alias for a single evaluator visitor function. */
	using FEvaluatorVisitorFunc = TFunctionRef<void(UTakeRecorderRelevancyEvaluator*)>;

	FTakeRecorderRelevancyActiveRuleSet() = default;
	~FTakeRecorderRelevancyActiveRuleSet();

	/** Not copyable or movable, as the editor object replacement delegate is bound to this address while activated. */
	FTakeRecorderRelevancyActiveRuleSet(const FTakeRecorderRelevancyActiveRuleSet&) = delete;
	FTakeRecorderRelevancyActiveRuleSet& operator=(const FTakeRecorderRelevancyActiveRuleSet&) = delete;

	/**
	 * Sorts the evaluators of InRuleSet and creates their state. Evaluators that can judge none of the candidate classes are skipped,
	 * so every candidate passes them. Call once, before any candidate is added, or again after Deactivate.
	 *
	 * @param InWorld				World the candidates belong to.
	 * @param InRuleSet				Rule set to run. Null evaluators are ignored. The evaluators are shared, not copied, and InRuleSet is not kept.
	 * @param InCandidateClasses	Classes every candidate is one of. Empty means UObject.
	 */
	void Activate(UWorld& InWorld, const FTakeRecorderRelevancyRuleSet& InRuleSet, TConstArrayView<const UClass*> InCandidateClasses);

	/** Releases the evaluators' state, and forgets the evaluators and every candidate slot. */
	void Deactivate();

	/** @return True if every evaluator is still alive. */
	bool AreAllEvaluatorsValid() const;

	/**
	 * @return True if the rule set can take part in the monitor's relevancy decision: it was given a valid evaluator, even one that
	 * was skipped, or it is unresolved. A rule set that cannot contribute never admits or accepts a candidate, and a monitor where no
	 * rule set can contribute uses its fallback instead. A rule set whose evaluators were all skipped admits and accepts every
	 * candidate, and an unresolved one accepts none.
	 */
	bool CanContribute() const
	{
		return bUnresolved || bAnyEvaluatorValid;
	}

	/**
	 * Runs the OnAdmission evaluators against a prospective candidate.
	 *
	 * @param InContext		The prospective candidate.
	 * @return True if the rule set was given a valid evaluator and every OnAdmission evaluator accepts the candidate.
	 */
	bool IsAdmitted(const FTakeRecorderRelevancyContext& InContext) const;

	/**
	 * Grows the per-slot state by one and notifies every evaluator. Call after the monitor has added the candidate, with
	 * InSlot being the new highest slot.
	 *
	 * @param InSlot			Slot of the new candidate.
	 * @param InCandidate		The new candidate.
	 * @param bInAdmitted		Result of IsAdmitted for the candidate. A rule set that did not admit it never evaluates it.
	 * @param bInWasRelevant	True if the candidate returns after being reported relevant, so its previous result is relevant.
	 */
	void OnCandidateAdded(int32 InSlot, UObject& InCandidate, bool bInAdmitted, bool bInWasRelevant);

	/**
	 * Applies RemoveAtSwap to the per-slot state and notifies every evaluator.
	 *
	 * @param InRemovedSlot		Slot of the removed candidate.
	 * @param InMovedFromSlot	Previous slot of the candidate that now occupies InRemovedSlot, or INDEX_NONE if the removed
	 *							candidate was in the last slot.
	 */
	void OnCandidateRemovedSwap(int32 InRemovedSlot, int32 InMovedFromSlot);

	/**
	 * Keeps the evaluation scratch large enough that Evaluate does not allocate.
	 *
	 * @param InNumCandidates	Candidate capacity of the monitor.
	 */
	void ReserveCandidates(int32 InNumCandidates);

	/**
	 * Evaluates the PerUpdate evaluators against every admitted candidate and stores the result, which GetRelevantMask
	 * returns until the next call. Also becomes the previous result that evaluators see on the next call.
	 *
	 * @param InWorld				World the candidates belong to.
	 * @param InObjects				Candidates, indexed by slot.
	 * @param InPendingRemovalMask	Per slot, true if the candidate is being removed. Such candidates are not evaluated, including
	 *								those an evaluator requests removal of during this call.
	 * @return False if an evaluator was destroyed, in which case no candidate is relevant to this rule set.
	 */
	[[nodiscard]] bool Evaluate(UWorld& InWorld, TConstArrayView<UObject*> InObjects, const TBitArray<>& InPendingRemovalMask);

	/** @return The result of the last Evaluate, one bit per slot. */
	const TBitArray<>& GetRelevantMask() const
	{
		return WorkingRelevantMask;
	}

	/**
	 * Visits all evaluators of the given type.
	 *
	 * @param InType	Type of evaluator to visit.
	 * @param InFunc	Called for each evaluator of that type.
	 */
	void VisitEvaluators(TSubclassOf<UTakeRecorderRelevancyEvaluator> InType, FEvaluatorVisitorFunc InFunc);

private:
	/** One evaluator of the rule set and the data kept for it. */
	struct FEvaluatorEntry
	{
		/** The evaluator. */
		TWeakObjectPtr<UTakeRecorderRelevancyEvaluator> Evaluator;

		/** State the evaluator created for this rule set. Null if it keeps none. */
		TUniquePtr<FTakeRecorderRelevancyEvaluatorState> State;

		/** Classes the evaluator judges. Empty if it judges every candidate. */
		TArray<const UClass*> PartialClasses;

		/** One bit per slot, set if the evaluator judges the candidate. Empty if it judges every candidate. */
		TBitArray<> JudgedMask;

#if WITH_EDITOR
		/** True if the evaluator replaced another and its per-slot data has not been resynced with the current candidates yet. Slot changes skip it until then. */
		bool bNeedsCandidateResync = false;

		/** Incremented each time the evaluator is replaced, so a resync can tell it was replaced during one of its own calls. */
		uint32 ReplacementSerial = 0;
#endif // WITH_EDITOR
	};

#if WITH_EDITOR
	/** Points the rule set at the new instance of each evaluator that was replaced, such as when a Blueprint evaluator is recompiled. */
	void HandleObjectsReplaced(const TMap<UObject*, UObject*>& InReplacementMap);

	/** Rebuilds the per-slot data of each replaced evaluator from every current candidate, so it matches the slots again. */
	void ResyncReplacedEvaluators(TConstArrayView<UObject*> InObjects);

	/** Handle of the object replacement binding. */
	FDelegateHandle ObjectsReplacedHandle;

	/** True if any evaluator needs its per-slot data resynced. See FEvaluatorEntry::bNeedsCandidateResync. */
	bool bAnyNeedsCandidateResync = false;

	/**
	 * States of replaced evaluators. An evaluator can be replaced during one of its own calls, which may still be using its
	 * state, so the state is kept until the next evaluation starts.
	 */
	TArray<TUniquePtr<FTakeRecorderRelevancyEvaluatorState>> RetiredStates;
#endif // WITH_EDITOR

	/** Classes every candidate is one of. */
	TArray<const UClass*> CandidateClasses;

	/** True if Activate was given at least one valid evaluator, even if every one was skipped. */
	bool bAnyEvaluatorValid = false;

	/** True if the rule set Activate was given could not be found. It accepts nothing, but can still contribute. */
	bool bUnresolved = false;

	/** Every valid evaluator that was not skipped and the data kept for it, in authored order. */
	TArray<FEvaluatorEntry> Evaluators;

	/** Indices into Evaluators of the evaluators evaluated once on admission. */
	TArray<int32> AdmissionIndices;

	/** Indices into Evaluators of the evaluators evaluated every update, sorted by descending priority. */
	TArray<int32> UpdateIndices;

	/** World the candidates belong to. */
	TWeakObjectPtr<UWorld> World;

	/** Per slot, true if the OnAdmission evaluators accepted the candidate. */
	TBitArray<> AdmittedMask;

	/** Per slot, this rule set's result from the previous evaluation. Independent of other rule sets so hysteresis is too. */
	TBitArray<> PreviousRelevantMask;

	/** Per slot, this rule set's result for the current evaluation. Reused, and its capacity kept at or above the candidate capacity. */
	TBitArray<> WorkingRelevantMask;

	/** Candidates handed to an evaluator that judges only some of them. Reused, and its capacity kept at or above the candidate capacity. */
	TBitArray<> PartialRelevantMask;
};

} // namespace UE::TakesCore
