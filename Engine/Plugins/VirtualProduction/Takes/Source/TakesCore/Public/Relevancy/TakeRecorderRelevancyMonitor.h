// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/BitArray.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "CoreTypes.h"
#include "Misc/CoreMiscDefines.h"
#include "Relevancy/ITakeRecorderRelevancyMonitor.h"
#include "Templates/Function.h"
#include "Templates/SubclassOf.h"
#include "Templates/UniquePtr.h"
#include "UObject/ObjectKey.h"
#include "UObject/WeakObjectPtrTemplates.h"

#define UE_API TAKESCORE_API

class UClass;
class UObject;
class UWorld;
struct FTakeRecorderRelevancyRuleSet;

namespace UE::TakesCore
{

class FTakeRecorderRelevancyActiveRuleSet;

/** Configuration of a relevancy monitor. */
struct UE_EXPERIMENTAL(6.0, "Take Recorder Relevancy is experimental and may change in a future release.") FTakeRecorderRelevancyMonitorSettings
{
	/** How candidates are treated once relevant. */
	ETakeRecorderRelevancyMode Mode = ETakeRecorderRelevancyMode::EveryChange;

	/**
	 * If true and no rule set has an evaluator, every candidate is relevant. If false, having no evaluators means nothing is relevant.
	 * An unresolved rule set, and one whose evaluators were all skipped for the candidate classes, count as having evaluators. An
	 * unresolved rule set accepts nothing, and one whose evaluators were all skipped accepts every candidate.
	 */
	bool bRelevantWhenNoEvaluators = false;

	/** Classes every candidate is one of. Evaluators that can judge none of them are skipped. Empty means UObject. */
	TArray<const UClass*> CandidateClasses;
};

/** Why a candidate is removed from a monitor. */
enum class UE_EXPERIMENTAL(6.0, "Take Recorder Relevancy is experimental and may change in a future release.") ETakeRecorderRelevancyRemoval : uint8
{
	/** The candidate is being destroyed. No transition is reported for it. */
	Destroyed,

	/**
	 * The candidate has disappeared but may return. In EveryChange mode, a candidate last reported relevant is reported
	 * irrelevant at the next update, unless it is added again before then.
	 */
	Unregistered
};

/**
 * Evaluates relevancy rule sets against candidate objects, and reports when a candidate's relevancy changes. A candidate is relevant if any rule
 * set accepts it, and a rule set accepts it only if all of its evaluators do.
 * Subclasses decide which objects become candidates. The monitor owns the candidates and their slots, and the rule sets only
 * evaluate them. Relevancy is evaluated only in Update, which the owner calls. Experimental.
 *
 * A monitor is configured once, when it is initialized, and its configuration is fixed until it is destroyed: its settings, world,
 * rule sets and their evaluators, and each evaluator's coverage, phase and priority. To change any of them, destroy the monitor and
 * create a new one. Candidates change throughout its life, and evaluators may read their own property values each evaluation (see
 * UTakeRecorderRelevancyEvaluator).
 *
 * Game thread only. Candidates added or removed from an evaluator or a handler are applied afterwards, in the order the calls
 * were made. Removing a candidate cancels any of its transitions not yet reported, except that unregistering a candidate that
 * is already absent keeps its BecameIrrelevant. The owner must keep every evaluator alive until the monitor is destroyed, and must
 * not destroy the monitor from an evaluator or a handler. If an evaluator is destroyed anyway, no candidate is relevant to its
 * rule set from then on.
 */
class UE_EXPERIMENTAL(6.0, "Take Recorder Relevancy is experimental and may change in a future release.") FTakeRecorderRelevancyMonitor : public ITakeRecorderRelevancyMonitor
{
public:
	/** Releases the state of every evaluator of every rule set. */
	UE_API virtual ~FTakeRecorderRelevancyMonitor() override;

	UE_NONCOPYABLE(FTakeRecorderRelevancyMonitor);

	//~ Begin ITakeRecorderRelevancyMonitor
	UE_API virtual void Update() override;
	UE_API virtual void SetOnRelevancyChanged(FOnRelevancyChanged InHandler) override;
	UE_API virtual void ClearOnRelevancyChanged() override;
	UE_API virtual void VisitEvaluators(TSubclassOf<UTakeRecorderRelevancyEvaluator> InType, FEvaluatorVisitorFuncRef InFunc) override;
	//~ End ITakeRecorderRelevancyMonitor

protected:
	/**
	 * Only a subclass can create a monitor, as it decides which objects become candidates.
	 *
	 * @param InSettings	Configuration of the monitor.
	 */
	UE_API explicit FTakeRecorderRelevancyMonitor(const FTakeRecorderRelevancyMonitorSettings& InSettings);

	/**
	 * Creates an active rule set for each entry of InRuleSets, then sorts their evaluators and creates their state. Call once, before adding candidates.
	 *
	 * @param InWorld		World the candidates belong to.
	 * @param InRuleSets	Rule sets to evaluate. Null evaluators are ignored. See FTakeRecorderRelevancyMonitorSettings::bRelevantWhenNoEvaluators.
	 * @return False if the monitor has already been initialized, in which case nothing is changed.
	 */
	[[nodiscard]] UE_API bool InitializeRuleSets(UWorld& InWorld, TConstArrayView<FTakeRecorderRelevancyRuleSet> InRuleSets);

	/**
	 * Adds InCandidate if it is valid, in the monitored world, not already a candidate and admitted by at least one rule set,
	 * meaning every OnAdmission evaluator of that rule set accepts it. Never evaluates PerUpdate evaluators. A candidate removed as
	 * Unregistered and added again before the next update keeps its relevancy.
	 */
	UE_API void AddCandidate(UObject& InCandidate);

	/**
	 * Removes the candidate with InCandidateKey, if there is one, and cancels its transitions not yet reported. Unregistering a
	 * candidate that is already absent changes nothing, so its BecameIrrelevant is still reported.
	 *
	 * @param InCandidateKey	Key of the candidate to remove.
	 * @param InReason			Why the candidate is removed.
	 */
	UE_API void RemoveCandidate(FObjectKey InCandidateKey, ETakeRecorderRelevancyRemoval InReason);

	/**
	 * Runs the first evaluation without firing the delegate. Call once, after the initial candidates are added.
	 *
	 * @return Candidates relevant right now, which count as reported. In FirstChange mode they are already removed from the candidate set.
	 */
	UE_API TArray<UObject*> EvaluateInitialCandidates();

	/** @return The world being monitored if applicable. */
	const TWeakObjectPtr<UWorld>& GetMonitoredWorld() const
	{
		return World;
	}

	/**
	 * Calls InFunc for every candidate that was relevant at the last evaluation. In FirstChange mode a candidate is removed as soon
	 * as it becomes relevant, so InFunc is never called. InFunc may add or remove candidates. A candidate removed by an earlier
	 * call is skipped, and one added is not visited.
	 *
	 * @param InFunc	Called with each relevant candidate.
	 */
	UE_API void ForEachRelevantCandidate(TFunctionRef<void(UObject&)> InFunc) const;

private:
	/** Lifecycle of the monitor. Candidates can only be added, removed or evaluated while Active. */
	enum class EState : uint8
	{
		Uninitialized,
		Initializing,
		Active,
		ShuttingDown
	};

	/** A relevancy transition waiting to be reported. */
	struct FRelevancyChange
	{
		/** Key of the candidate whose relevancy changed. Resolves to the candidate while it exists. */
		FObjectKey CandidateKey;

		/** The direction of the transition. */
		ERelevancyChangeType ChangeType = ERelevancyChangeType::BecameRelevant;

		/** True if the candidate was removed before the transition was reported. */
		bool bCancelled = false;

		/** True once the transition has been reported. */
		bool bDelivered = false;
	};

	/** An addition or removal requested while the candidate set could not change, applied later in request order. */
	struct FDeferredOperation
	{
		/** Whether the operation adds or removes a candidate. */
		enum class EType : uint8
		{
			Add,
			Remove
		};

		/** Whether the operation adds or removes a candidate. */
		EType Type = EType::Add;

		/** Key of the candidate. For additions, resolved to the candidate when the operation is applied. */
		FObjectKey CandidateKey;

		/** Why the candidate is removed. Unused for additions. */
		ETakeRecorderRelevancyRemoval Reason = ETakeRecorderRelevancyRemoval::Destroyed;
	};

	/**
	 * Per-slot state of every candidate. Each array holds one entry per candidate at the candidate's slot. Add and RemoveAtSwap keep the
	 * arrays and the slot lookup by key aligned, so callers only read and write individual entries.
	 */
	class FCandidateSlots
	{
	public:
		/**
		 * Appends a candidate in a new last slot.
		 *
		 * @param InKey			Key of the candidate. Must not already have a slot.
		 * @param bInIsRelevant	Initial previous and delivered relevancy of the candidate.
		 * @return The new slot.
		 */
		int32 Add(FObjectKey InKey, bool bInIsRelevant);

		/**
		 * Removes the candidate at InSlot by moving the last candidate into its place. Never releases memory.
		 *
		 * @param InSlot	Slot to remove. Must be valid.
		 * @return The slot the moved candidate came from, or INDEX_NONE if InSlot was the last slot and nothing moved.
		 */
		int32 RemoveAtSwap(int32 InSlot);

		/** Asserts that every per-slot array and the slot lookup hold one entry per candidate. */
		void CheckIntegrity() const;

		/** @return The number of candidates. */
		int32 Num() const
		{
			return Keys.Num();
		}

		/** @return The number of candidates that fit without reallocating. */
		int32 Max() const
		{
			return Keys.Max();
		}

		/** @return The slot of the candidate with InKey, or null if it has none. Invalidated by Add and RemoveAtSwap. */
		const int32* FindSlot(FObjectKey InKey) const
		{
			return SlotByKey.Find(InKey);
		}

		/** @return True if the candidate with InKey has a slot. */
		bool Contains(FObjectKey InKey) const
		{
			return SlotByKey.Contains(InKey);
		}

		/** @return Key of the candidate at InSlot. Resolves to the candidate while it exists. */
		FObjectKey GetKey(int32 InSlot) const
		{
			return Keys[InSlot];
		}

		/** Stores the candidate at InSlot as resolved for the current evaluation. */
		void SetResolvedObject(int32 InSlot, UObject* InObject)
		{
			ResolvedObjects[InSlot] = InObject;
		}

		/** @return Candidate per slot, resolved at the start of the current evaluation. Backs FTakeRecorderRelevancyBatch::Objects. */
		TConstArrayView<UObject*> GetResolvedObjects() const
		{
			return ResolvedObjects;
		}

		/** @return True if the candidate at InSlot was relevant at the previous evaluation. */
		bool WasPreviouslyRelevant(int32 InSlot) const
		{
			return PreviousRelevantMask[InSlot];
		}

		/** Records whether the candidate at InSlot is relevant at the current evaluation, for comparison at the next. */
		void SetPreviouslyRelevant(int32 InSlot, bool bInIsRelevant)
		{
			PreviousRelevantMask[InSlot] = bInIsRelevant;
		}

		/** @return Per slot, true if the candidate was relevant at the previous evaluation. */
		const TBitArray<>& GetPreviousRelevantMask() const
		{
			return PreviousRelevantMask;
		}

		/** @return True if the candidate at InSlot was last reported relevant. */
		bool WasDeliveredRelevant(int32 InSlot) const
		{
			return DeliveredRelevantMask[InSlot];
		}

		/** Records whether the candidate at InSlot was last reported relevant. */
		void SetDeliveredRelevant(int32 InSlot, bool bInIsRelevant)
		{
			DeliveredRelevantMask[InSlot] = bInIsRelevant;
		}

		/** @return True if the removal of the candidate at InSlot has been requested but not yet applied. */
		bool IsPendingRemoval(int32 InSlot) const
		{
			return PendingRemovalMask[InSlot];
		}

		/** Records that the removal of the candidate at InSlot has been requested. Cleared when the slot is removed. */
		void MarkPendingRemoval(int32 InSlot)
		{
			PendingRemovalMask[InSlot] = true;
		}

		/** @return Per slot, true if the candidate's removal has been requested but not yet applied. Such slots are not evaluated. */
		const TBitArray<>& GetPendingRemovalMask() const
		{
			return PendingRemovalMask;
		}

	private:
		/**
		 * Candidate key per slot. Resolves to the candidate while it exists, and still identifies it in SlotByKey after it is destroyed.
		 * A key resolves like a weak pointer, so no weak pointer is kept alongside it.
		 */
		TArray<FObjectKey> Keys;

		/** Candidate per slot, resolved at the start of every evaluation. */
		TArray<UObject*> ResolvedObjects;

		/** Combined relevancy result of every rule set per slot from the previous evaluation. */
		TBitArray<> PreviousRelevantMask;

		/** Per slot, true if the candidate was last reported relevant. */
		TBitArray<> DeliveredRelevantMask;

		/** Per slot, true if the candidate's removal has been requested but not yet applied. */
		TBitArray<> PendingRemovalMask;

		/** Slot of each candidate, for removal by key. */
		TMap<FObjectKey, int32> SlotByKey;
	};

	/** @return True if additions and removals must be queued rather than applied now. */
	bool IsMutationDeferred() const;

	/** Tries to add InCandidate to the candidate set. See AddCandidate. */
	void TryAdmit(UObject* InCandidate);

	/** Removes the candidate with InCandidateKey and records its absence when it may return relevant. */
	void ApplyRemoval(FObjectKey InCandidateKey, ETakeRecorderRelevancyRemoval InReason);

	/** Removes the candidate at InSlot by swapping the last candidate into its place, and notifies every evaluator. */
	void RemoveSlot(int32 InSlot);

	/**
	 * Clears a returning candidate's pending absence.
	 *
	 * @return True if the candidate was last reported relevant before it left.
	 */
	bool ReclaimAbsence(FObjectKey InCandidateKey);

	/** Clears the transitions and reserves room for every transition the coming update can queue. */
	void ResetPendingChanges();

	/** Queues a transition to be reported by this update. */
	void AddPendingChange(FObjectKey InCandidateKey, ERelevancyChangeType InChangeType);

	/**
	 * Cancels the candidate's transition if it has not been reported yet.
	 *
	 * @param InCandidateKey			Key of the candidate.
	 * @param bInKeepBecameIrrelevant	True to leave a BecameIrrelevant transition in place and cancel only BecameRelevant.
	 */
	void CancelPendingChange(FObjectKey InCandidateKey, bool bInKeepBecameIrrelevant);

	/** Queues BecameIrrelevant for every candidate that left while relevant and has not returned. */
	void ResolveAbsentCandidates();

	/**
	 * Drops dead candidates, evaluates every PerUpdate evaluator, queues transitions and, in FirstChange mode, removes candidates
	 * that became relevant. Does not report.
	 */
	void EvaluateCandidates();

	/** Reports every pending transition that has not been cancelled. */
	void DispatchPendingChanges();

	/** Applies queued additions and removals in request order, up to a limit per call. */
	void DrainDeferredOperations();

	/** Reports, once, that an evaluator was destroyed while the monitor was active. */
	void ReportMissingEvaluator();

	/** Configuration of the monitor. */
	FTakeRecorderRelevancyMonitorSettings Settings;

	/** Handler that receives relevancy transitions. */
	FOnRelevancyChanged OnRelevancyChanged;

	/** World being monitored. */
	TWeakObjectPtr<UWorld> World;

	/** Lifecycle of the monitor. */
	EState State = EState::Uninitialized;

	/** Per-slot state of every candidate. */
	FCandidateSlots Slots;

	/** Combined relevancy result of every rule set per slot for the current evaluation. Reused, and its capacity kept at or above the candidate capacity. */
	TBitArray<> WorkingRelevantMask;

	/** Transitions to be reported by the current update. Reused, and reserved at the start of each update. */
	TArray<FRelevancyChange> PendingChanges;

	/** Index into PendingChanges of each candidate's transition. A candidate has at most one per update. */
	TMap<FObjectKey, int32> PendingIndexByKey;

	/** Slots to remove in FirstChange mode, in ascending order. Reused, and its capacity kept at or above the candidate capacity. */
	TArray<int32> SlotsToRemove;

	/** Candidates removed as Unregistered while last reported relevant, reported irrelevant at the next update unless they return. */
	TSet<FObjectKey> AbsentCandidates;

	/** How the monitor holds an active rule set. Heap allocated, so an active rule set never moves once activated. */
	using FActiveRuleSetPtr = TUniquePtr<FTakeRecorderRelevancyActiveRuleSet>;

	/** Independent groups of evaluators, one per rule set. A candidate is relevant if any of them accepts it. */
	TArray<FActiveRuleSetPtr> ActiveRuleSets;

	/** True if at least one rule set has an evaluator. Fixed once initialized. */
	bool bHasEvaluators = false;

	/** Additions and removals waiting to be applied, in request order. */
	TArray<FDeferredOperation> DeferredOperations;

	/** Greater than zero while an evaluator or handler is being called. The candidate set must not change during this time. */
	int32 MutationLockDepth = 0;

	/** True while Update or EvaluateInitialCandidates is running. */
	bool bIsUpdating = false;

	/** True while queued operations are being applied. */
	bool bIsDraining = false;

	/** True once a destroyed evaluator has been reported. */
	bool bReportedMissingEvaluator = false;

	/** True once the per-call limit on queued operations has been reported. */
	bool bReportedDrainLimit = false;
};

} // namespace UE::TakesCore

#undef UE_API
