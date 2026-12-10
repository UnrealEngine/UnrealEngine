// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/BitArray.h"
#include "Containers/ContainersFwd.h"
#include "CoreTypes.h"
#include "EngineDefines.h"
#include "Misc/CoreMiscDefines.h"
#include "Relevancy/TakeRecorderRelevancyContext.h"
#include "Relevancy/TakeRecorderRelevancyEvaluatorState.h"
#include "Templates/SubclassOf.h"
#include "Templates/UniquePtr.h"
#include "UObject/Object.h"
#include "UObject/ObjectMacros.h"

#include "TakeRecorderRelevancyEvaluator.generated.h"

#define UE_API TAKESCORE_API

class UClass;
class UWorld;
struct FTakeRecorderRelevancyBatch;

/** When the monitor evaluates an evaluator. */
UENUM(BlueprintType, meta = (DevelopmentStatus = "Experimental"))
enum class UE_EXPERIMENTAL(6.0, "Take Recorder Relevancy is experimental and may change in a future release.") ETakeRecorderRelevancyEvaluationPhase : uint8
{
	/** Evaluated once when an object enters the candidate set. The result must not change over the object's lifetime. */
	OnAdmission,

	/** Evaluated every update against every candidate still considered relevant. */
	PerUpdate
};

/**
 * Evaluates which objects are relevant to a recording. Evaluators in one rule set are combined with AND, so an object is relevant to a
 * rule set only if every evaluator in it reports the object as relevant. A monitor combines its rule sets with OR.
 *
 * Authored configuration is stored in properties. Those that can be edited per instance (C++ properties marked EditAnywhere or
 * EditInstanceOnly, and Blueprint variables marked Instance Editable) are its settings, which rule set definitions store and match
 * to the evaluator's properties by name. Data that belongs to one take of one monitor lives in a state object
 * from CreateState, never on the evaluator, so one instance can serve several rule sets and monitors at once. A Blueprint
 * evaluator has no state object, so it must not write to its own variables while evaluating.
 *
 * Configuration changed during a take is only guaranteed to apply from the next take, unless the evaluator documents the
 * property as editable during a take. Priority and evaluation phase are read once, when the monitor starts.
 */
UCLASS(MinimalAPI, Abstract, Blueprintable, EditInlineNew, CollapseCategories, Experimental)
class UE_EXPERIMENTAL(6.0, "Take Recorder Relevancy is experimental and may change in a future release.") UTakeRecorderRelevancyEvaluator : public UObject
{
	GENERATED_BODY()

public:
	/**
	 * Gets the classes of object this evaluator can judge. A monitor whose candidates can never be of these classes skips the
	 * evaluator, and candidates that are not of these classes pass it. Read once when a monitor starts.
	 *
	 * @return The classes. Defaults to UObject, so every object is judged. Null entries are ignored. An empty array or only null entries means everything is considered.
	 */
	UFUNCTION(BlueprintNativeEvent, BlueprintPure, Category = "Relevancy")
	UE_API TArray<TSubclassOf<UObject>> GetCandidateClasses() const;

	/**
	 * Checks whether a monitor would evaluate this evaluator or skip it, based on GetCandidateClasses.
	 *
	 * @param InCandidateClasses	Classes every candidate of the monitor is one of. Empty means UObject.
	 * @return True if the evaluator can judge at least some of the candidates, false if the monitor would skip it.
	 */
	UE_API bool CanEvaluateAnyOf(TConstArrayView<const UClass*> InCandidateClasses) const;

	/** @return True if the evaluator measures from the actor that owns it, so it means nothing without one. */
	UFUNCTION(BlueprintNativeEvent, BlueprintPure, Category = "Relevancy")
	UE_API bool UsesOwningActor() const;

	/** @return When the monitor evaluates this evaluator. Read once when a monitor starts. */
	UFUNCTION(BlueprintNativeEvent, BlueprintPure, Category = "Relevancy")
	UE_API ETakeRecorderRelevancyEvaluationPhase GetEvaluationPhase() const;

	/**
	 * Evaluation order among PerUpdate evaluators of a rule set. Higher priority runs first, and each evaluator only sees the
	 * candidates the ones before it accepted, so cheap and highly selective evaluators should use a high priority. Read once
	 * when a monitor starts.
	 *
	 * @return The priority. Defaults to 0.
	 */
	UFUNCTION(BlueprintNativeEvent, BlueprintPure, Category = "Relevancy")
	UE_API int32 GetPriority() const;

	/**
	 * Creates the data this evaluator keeps for one rule set of one monitor. Called before the first evaluation of a take, and
	 * the state is released after the last.
	 *
	 * @param InWorld	World the candidates live in.
	 * @return The state, or null if the evaluator keeps no per-take data.
	 */
	virtual TUniquePtr<FTakeRecorderRelevancyEvaluatorState> CreateState(UWorld& InWorld) const
	{
		return nullptr;
	}

	/**
	 * A new candidate now occupies InSlot, which is always the current highest slot. Grow any per-candidate arrays in the state by one.
	 *
	 * @param InState	State from CreateState, or null if there is none.
	 * @param InSlot	Slot of the new candidate.
	 * @param InObject	The new candidate.
	 */
	virtual void OnCandidateAdded(FTakeRecorderRelevancyEvaluatorState* InState, int32 InSlot, UObject& InObject) const
	{
	}

	/**
	 * The candidate at InRemovedSlot is gone. Apply RemoveAtSwap to any per-candidate arrays in the state.
	 *
	 * @param InState			State from CreateState, or null if there is none.
	 * @param InRemovedSlot		Slot of the removed candidate.
	 * @param InMovedFromSlot	Previous slot of the candidate that now occupies InRemovedSlot, or INDEX_NONE if the removed
	 *							candidate was in the last slot.
	 */
	virtual void OnCandidateRemovedSwap(FTakeRecorderRelevancyEvaluatorState* InState, int32 InRemovedSlot, int32 InMovedFromSlot) const
	{
	}

	/**
	 * Clears the bit of every candidate this evaluator rejects. Only set bits need to be visited, and a bit that is clear on
	 * entry must never be set. The default implementation calls IsRelevant for each set bit.
	 *
	 * @param InBatch			The candidates, indexed by slot, and the evaluator's state.
	 * @param InOutRelevant		One bit per slot. Set on entry for candidates still considered relevant.
	 */
	UE_API virtual void Evaluate(const FTakeRecorderRelevancyBatch& InBatch, TBitArray<>& InOutRelevant) const;

	/**
	 * Tests a single object. Used for OnAdmission evaluators, by the default Evaluate and for one-off queries. Callers may pass
	 * any object, so implementations must validate the target.
	 *
	 * @param InContext		The context to test.
	 * @return True if the context is relevant. The base implementation accepts every valid context.
	 */
	UFUNCTION(BlueprintNativeEvent, BlueprintPure, Category = "Relevancy")
	UE_API bool IsRelevant(const FTakeRecorderRelevancyContext& InContext) const;

#if UE_ENABLE_DEBUG_DRAWING
	/** Name of the show flag under which evaluators are drawn. */
	static constexpr const TCHAR* DebugShowFlagName = TEXT("TakeRecorderRelevancyEvaluators");

	/**
	 * Draws what this evaluator measures, such as the area it accepts. Called by its owner while the show flag is on.
	 *
	 * @param InWorld	World to draw in.
	 */
	virtual void DrawDebug(UWorld& InWorld) const
	{
	}
#endif // UE_ENABLE_DEBUG_DRAWING

protected:
	/** Native implementation of GetCandidateClasses. */
	UE_API virtual TArray<TSubclassOf<UObject>> GetCandidateClasses_Implementation() const;

	/** Native implementation of GetEvaluationPhase. */
	virtual ETakeRecorderRelevancyEvaluationPhase GetEvaluationPhase_Implementation() const
	{
		return ETakeRecorderRelevancyEvaluationPhase::PerUpdate;
	}

	/** Native implementation of GetPriority. */
	virtual int32 GetPriority_Implementation() const
	{
		return 0;
	}

	/** Native implementation of UsesOwningActor. */
	virtual bool UsesOwningActor_Implementation() const
	{
		return false;
	}

	/** Native implementation of IsRelevant. */
	virtual bool IsRelevant_Implementation(const FTakeRecorderRelevancyContext& InContext) const
	{
		return ::IsValid(InContext.TargetObject);
	}
};

#undef UE_API
