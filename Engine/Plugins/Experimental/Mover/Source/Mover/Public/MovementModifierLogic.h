// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "MoverTypes.h"
#include "Templates/SubclassOf.h"
#include "MovementModifierLogic.generated.h"

#define UE_API MOVER_API

class FScopedMovementModifierLogicContext;
struct FMoverSimContext;
struct FMoverTimeStep;
struct FMoverTickStartData;
struct FMoverSyncState;
struct FMoverAuxStateContext;

/** Parameters used when a modifier logic object is registered with, or unregistered from, a simulation. */
struct FInstancedMovementModifierRegistrationParams
{
	const FMoverSimContext& SimContext;
};

/**
 * Parameters used when a modifier instance becomes active. The state is read-only: activation runs before this substep's
 * movement, which generates from the starting state, so writes here wouldn't affect it. To change position, orientation or
 * velocity before movement, queue an instant movement effect.
 */
struct FInstancedMovementModifierActivatedParams
{
	const FMoverSimContext& SimContext;
	const FMoverTimeStep& TimeStep;
	const FMoverTickStartData& StartingState;
	const FMoverSyncState& SyncState;
	const FMoverAuxStateContext& AuxState;
};

/** Parameters used when a modifier instance is deactivated. */
struct FInstancedMovementModifierDeactivatedParams
{
	const FMoverSimContext& SimContext;
	const FMoverTimeStep& TimeStep;
	const FMoverTickStartData& StartingState;
	const FMoverSyncState& SyncState;
	const FMoverAuxStateContext& AuxState;
};

/**
 * Parameters used before movement is generated and executed. The state is read-only, for the same reason as
 * FInstancedMovementModifierActivatedParams: queue an instant movement effect to change position, orientation or velocity.
 */
struct FInstancedMovementModifierPreMovementParams
{
	const FMoverSimContext& SimContext;
	const FMoverTimeStep& TimeStep;
	const FMoverTickStartData& StartingState;
	const FMoverSyncState& SyncState;
	const FMoverAuxStateContext& AuxState;
};

/** Parameters used after movement has been executed. */
struct FInstancedMovementModifierPostMovementParams
{
	const FMoverSimContext& SimContext;
	const FMoverTimeStep& TimeStep;
	const FMoverTickStartData& StartingState;
	FMoverSyncState& OutSyncState;
	FMoverAuxStateContext& OutAuxState;
};

/** Base per-activation state for an instanced movement modifier. */
USTRUCT()
struct FMovementModifierInstancedData
{
	GENERATED_BODY()

	UE_API FMovementModifierInstancedData();
	virtual ~FMovementModifierInstancedData() = default;

	virtual FMovementModifierInstancedData* Clone() const { return new FMovementModifierInstancedData(*this); }
	UE_API virtual UScriptStruct* GetScriptStruct() const;
	UE_API virtual bool operator==(const FMovementModifierInstancedData& Other) const;
	bool operator!=(const FMovementModifierInstancedData& Other) const { return !(*this == Other); }
	UE_API virtual void NetSerialize(FArchive& Ar);
	virtual void AddReferencedObjects(FReferenceCollector& Collector) const {}

	/**
	 * Allocates a default-initialized instance of the reflected data type, for callers that only know the
	 * UScriptStruct - a queue request that supplied no data, or a NetSerialize load changing type.
	 * @return null if DataType is not a usable FMovementModifierInstancedData subtype.
	 */
	static UE_API TSharedPtr<FMovementModifierInstancedData> MakeDefaultInstance(const UScriptStruct* DataType);

	UPROPERTY()
	double StartSimTimeMs = -UE_BIG_NUMBER;

	UPROPERTY()
	double DurationMs = -1.0;
};

template<>
struct TStructOpsTypeTraits<FMovementModifierInstancedData> : public TStructOpsTypeTraitsBase2<FMovementModifierInstancedData>
{
	enum
	{
		WithCopy = true
	};
};

/**
 * Stateless logic shared by all activations of one modifier type. Per-activation state lives in the instance
 * data, which the activation callbacks reach through AccessExecutionData.
 *
 * Logic objects are created on the game thread and registered with a simulation, which binds activations to
 * them by class. See UMoverSimulation::RegisterModifierLogicObject.
 *
 * Networking limitation: activations of the same logic and data type started in the same substep can't be told apart in
 * replicated state. If some of them can end while others continue, handles and activation callbacks may be attributed to the
 * wrong one on remote machines and in corrections (a warning is logged). Avoid starting such activations in the same substep, or
 * give them distinct data types. See FMovementModifierInstanceGroup::ApplyActivationChanges.
 *
 * TODO: blueprint support. Native only for now: the class is NotBlueprintable and its callbacks are C++ virtuals, 
 * so modifier logic can't yet be implemented or extended in Blueprint. Blueprint extension support will be added 
 * in a later change.
 */
UCLASS(MinimalAPI, Abstract, NotBlueprintable)
class UMovementModifierLogic : public UObject
{
	GENERATED_BODY()

public:
	UE_API UMovementModifierLogic();

	UScriptStruct* GetInstancedDataType() const { return InstancedDataStructType; }

	/**
	 * Returns true if data of DataType can be read through this logic's instanced data type: the same type or a subtype.
	 * Activation callbacks static_cast the data to that type, so binding incompatible data would read past it.
	 */
	bool IsCompatibleDataType(const UScriptStruct* DataType) const
	{
		return InstancedDataStructType && DataType && DataType->IsChildOf(InstancedDataStructType);
	}

	/**
	 * Called on the simulation thread when a staged registration or unregistration takes effect, at the start of the
	 * simulation's next tick. No activation is in scope, so these must not call AccessExecutionData.
	 */
	virtual void OnRegistered(const FInstancedMovementModifierRegistrationParams& Params) {}
	virtual void OnUnregistered(const FInstancedMovementModifierRegistrationParams& Params) {}

	virtual void OnActivated(const FInstancedMovementModifierActivatedParams& Params) {}
	virtual void OnDeactivated(const FInstancedMovementModifierDeactivatedParams& Params) {}
	virtual void OnPreMovement(const FInstancedMovementModifierPreMovementParams& Params) {}
	virtual void OnPostMovement(const FInstancedMovementModifierPostMovementParams& Params) {}
	UE_API virtual bool IsFinished(const FMoverTimeStep& TimeStep) const;

	/**
	 * Returns true if this logic's callbacks are safe to run off the game thread, e.g. on ChaosMover's physics thread: they must not
	 * touch actors, components or other game-thread-only objects. Simulations that tick off the game thread don't run logic that
	 * returns false.
	 */
	virtual bool SupportsAsync() const { return false; }

	/**
	 * Adds the gameplay tags carried by the activation described by InstanceData to InOutTags. This is the tag set a
	 * sync state's collected tags (UE::Mover::CollectGameplayTagsFromSyncState) report for the activation.
	 *
	 * Unlike the activation callbacks, the tag functions do NOT run inside the scoped execution context and must not call
	 * AccessExecutionData(): they are answered for a specific activation passed in directly, and are callable from the
	 * game thread against a sync state while the simulation is mid-tick. Implementations must therefore be a pure
	 * function of InstanceData and this object's configuration, so the same question always gets the same answer.
	 */
	virtual void GetGameplayTags(const FMovementModifierInstancedData& InstanceData, FGameplayTagContainer& InOutTags) const {}

	/**
	 * Reports whether the activation described by InstanceData carries the given tag. The default answers from
	 * GetGameplayTags; override only to answer more cheaply, and keep the two consistent. Same rules as GetGameplayTags.
	 */
	UE_API virtual bool HasGameplayTag(const FMovementModifierInstancedData& InstanceData, FGameplayTag TagToFind, bool bExactMatch) const;

protected:
	void SetInstancedDataType(UScriptStruct* InDataType) { InstancedDataStructType = InDataType; }

	template <typename DataType = FMovementModifierInstancedData>
	DataType& AccessExecutionData() const
	{
		check(CurrentInstancedData.IsValid());
		check(InstancedDataStructType == DataType::StaticStruct());
		return static_cast<DataType&>(*CurrentInstancedData);
	}

	UPROPERTY(EditDefaultsOnly, NoClear, Category = Mover, meta = (MetaStruct = "/Script/Mover.MovementModifierInstancedData"))
	TObjectPtr<UScriptStruct> InstancedDataStructType;

private:
	friend class FScopedMovementModifierLogicContext;
	TSharedPtr<FMovementModifierInstancedData> CurrentInstancedData;
};

/**
 * Represents one activation instance of a movement modifier: shared logic plus independently owned instance data.
 *
 * An instance can be known by its logic class before its logic object is bound. Activations are queued by class and
 * bound to the simulation's registered logic on the simulation thread, and a replicated activation arrives carrying
 * only its class. ResolveMissingLogicObjects binds both.
 */
USTRUCT()
struct FMovementModifierInstance
{
	GENERATED_BODY()

	UE_API FMovementModifierInstance();
	UE_API FMovementModifierInstance(const TSharedRef<FMovementModifierInstancedData>& InData, UMovementModifierLogic* InLogic);

	/** Creates an instance identified only by its logic class. The logic object is bound later, by ResolveMissingLogicObjects. */
	UE_API FMovementModifierInstance(const TSharedRef<FMovementModifierInstancedData>& InData, TSubclassOf<UMovementModifierLogic> InLogicClass);

	/** Returns true if a logic object is bound. An instance can know its logic class before then; see GetLogicClass. */
	bool HasLogicObject() const { return Logic != nullptr; }

	/** Returns the bound logic object, or null if none is bound yet. */
	UMovementModifierLogic* GetLogicObject() const { return Logic.Get(); }

	/** The class of the bound logic, or the class this instance will be bound to if no logic is bound yet. */
	const UClass* GetLogicClass() const { return Logic ? Logic->GetClass() : LogicClass.Get(); }

	/** Returns true if logic is bound and the data is of the type it expects. */
	UE_API bool HasValidLogicAndData() const;

	/** Answers the tag query against this activation's data. False when no logic is bound. */
	UE_API bool HasGameplayTag(FGameplayTag TagToFind, bool bExactMatch) const;

	/** Adds the tags this activation's logic reports for its data to InOutTags. Adds nothing when no logic is bound. */
	UE_API void GetGameplayTags(FGameplayTagContainer& InOutTags) const;

	/**
	 * Binds the logic object of an instance that has none, using its logic class. Only logic whose data type is
	 * compatible with this instance's data is bound, since the logic reads the data through that type.
	 * @return true if the instance has logic afterwards, whether it already did or was just bound.
	 */
	UE_API bool ResolveMissingLogicObjects(const TArray<TObjectPtr<UMovementModifierLogic>>& RegisteredLogic);

	const FMovementModifierInstancedData* GetData() const { return Data.Get(); }
	FMovementModifierInstancedData* GetMutableData() const { return Data.Get(); }

	UE_API void OnActivated(const FInstancedMovementModifierActivatedParams& Params) const;
	UE_API void OnDeactivated(const FInstancedMovementModifierDeactivatedParams& Params) const;
	UE_API void OnPreMovement(const FInstancedMovementModifierPreMovementParams& Params) const;
	UE_API void OnPostMovement(const FInstancedMovementModifierPostMovementParams& Params) const;
	UE_API bool IsFinished(const FMoverTimeStep& TimeStep) const;
	UE_API FMovementModifierInstance Clone() const;

	/**
	 * Handle identifying this activation, assigned when the request was queued. It is carried through clones
	 * so it stays valid across the sync state copies made for prediction and rollback, and is deliberately
	 * neither replicated nor part of equality: it is local to this client or server instance, so comparing it
	 * against an authority copy would report a difference that is not a real state divergence.
	 */
	const FMoverInstanceHandle& GetHandle() const { return Handle; }
	void SetHandle(const FMoverInstanceHandle& InHandle) { Handle = InHandle; }

	/** Reports the logic object, logic class and instance data to GC, so logic stays alive while any GC-visible state uses it. */
	UE_API void AddReferencedObjects(FReferenceCollector& Collector);

	/** Compares logic class and data. The logic object is not compared, so a replicated instance awaiting binding still matches. */
	UE_API bool operator==(const FMovementModifierInstance& Other) const;
	bool operator!=(const FMovementModifierInstance& Other) const { return !(*this == Other); }

	UE_API void NetSerialize(FArchive& Ar);

private:
	TSharedPtr<FMovementModifierInstancedData> Data;

	UPROPERTY(Transient)
	TObjectPtr<UMovementModifierLogic> Logic;

	/**
	 * Recorded whenever the class is known: from the bound logic, from a class-only queue request, or from NetSerialize.
	 * Lets the instance be identified and bound when it has no logic object.
	 */
	UPROPERTY(Transient)
	TObjectPtr<UClass> LogicClass;

	UPROPERTY(Transient)
	FMoverInstanceHandle Handle;
};

template<>
struct TStructOpsTypeTraits<FMovementModifierInstance> : public TStructOpsTypeTraitsBase2<FMovementModifierInstance>
{
	enum
	{
		WithCopy = true
	};
};

/**
 * The set of instanced movement modifiers currently active on a simulation.
 *
 * This group deliberately holds no pending/queued list. Activation requests are intake, and intake must
 * not be rewound by a rollback: a request the player has already made still stands after a correction.
 * The simulation therefore owns the (non-replicated, lock-protected) queue and hands this group the
 * modifiers to start each substep. What belongs in rewindable state is the activation itself - an entry
 * in ActiveModifiers carrying the StartSimTimeMs stamped when it started - because that is what a replay
 * must reproduce.
 */
USTRUCT(BlueprintType)
struct FMovementModifierInstanceGroup
{
	GENERATED_BODY()

	UE_API FMovementModifierInstanceGroup();
	UE_API FMovementModifierInstanceGroup(const FMovementModifierInstanceGroup& Other);
	UE_API FMovementModifierInstanceGroup& operator=(const FMovementModifierInstanceGroup& Other);
	UE_API bool operator==(const FMovementModifierInstanceGroup& Other) const;
	bool operator!=(const FMovementModifierInstanceGroup& Other) const { return !(*this == Other); }

	/** Starts each modifier in ModifiersToActivate that has bound logic and compatible data, stamping its start time from TimeStep. */
	UE_API void ActivateModifiers(TArrayView<const TSharedPtr<FMovementModifierInstance>> ModifiersToActivate, const FMoverSimContext& SimContext, const FMoverTimeStep& TimeStep, const FMoverTickStartData& StartingState, const FMoverSyncState& SyncState, const FMoverAuxStateContext& AuxState);
	/**
	 * Removes finished modifiers, then calls OnDeactivated on each. A modifier is no longer in the group when its
	 * OnDeactivated runs, so SyncState (which normally holds this group) is consistent while callbacks inspect it.
	 */
	UE_API void DeactivateFinishedModifiers(const FMoverSimContext& SimContext, const FMoverTimeStep& TimeStep, const FMoverTickStartData& StartingState, const FMoverSyncState& SyncState, const FMoverAuxStateContext& AuxState);

	/**
	 * Deactivates and removes every active modifier whose handle appears in HandlesToCancel.
	 *
	 * Cancellation goes through OnDeactivated directly rather than by forcing the finished check, because
	 * IsFinished is overridable: a logic class that decides completion on its own terms would otherwise ignore
	 * a cancel request entirely. As with DeactivateFinishedModifiers, modifiers are removed before their callbacks run.
	 *
	 * @return the number of modifiers that were cancelled.
	 */
	UE_API int32 CancelModifiers(TArrayView<const FMoverInstanceHandle> HandlesToCancel, const FMoverSimContext& SimContext, const FMoverTimeStep& TimeStep, const FMoverTickStartData& StartingState, const FMoverSyncState& SyncState, const FMoverAuxStateContext& AuxState);

	/**
	 * Deactivates and removes every active modifier that reports TagToCancel, the same way CancelModifiers does.
	 * @return the number of modifiers that were cancelled.
	 */
	UE_API int32 CancelModifiersWithTag(FGameplayTag TagToCancel, bool bExactMatch, const FMoverSimContext& SimContext, const FMoverTimeStep& TimeStep, const FMoverTickStartData& StartingState, const FMoverSyncState& SyncState, const FMoverAuxStateContext& AuxState);

	/** @return the active modifier carrying this handle, or null if no active modifier does. */
	UE_API const FMovementModifierInstance* FindActiveModifier(const FMoverInstanceHandle& Handle) const;

	/**
	 * @return the first active modifier whose logic is of LogicClass or a subclass of it, or null if there is none. Matched on the logic
	 * class, so a replicated activation whose logic object isn't bound yet is found too.
	 */
	UE_API const FMovementModifierInstance* FindActiveModifierByLogicClass(const UClass* LogicClass) const;

	/** @return true if any active modifier reports the given tag. */
	UE_API bool HasActiveModifierWithTag(FGameplayTag TagToFind, bool bExactMatch) const;

	/** Adds the gameplay tags of every active modifier in this group to InOutTags. */
	UE_API void GetActiveModifierTags(FGameplayTagContainer& InOutTags) const;

	/**
	 * For active modifiers that changed outside this simulation's tick: an interpolated sim proxy's replicated state, or the
	 * authority state a rollback restores. Binds logic to every activation in Current (and to those that ended), so tag queries on
	 * Current answer, then fires OnActivated / OnDeactivated on the activations that started and ended between Previous and Current.
	 * A continuing activation keeps its partner's logic, even if that logic has since been unregistered; the rest bind from
	 * RegisteredLogic.
	 *
	 * Limitation: activations of the same logic and data type started in the same substep share a key, so they can't be told apart.
	 * While they all continue, pairing them in order is correct. If some end while others continue, a survivor can take an ended
	 * activation's handle and OnDeactivated can run for the wrong one. A warning is logged when this happens (see
	 * HasIndistinguishableActivationCountChange).
	 *
	 * Handles aren't replicated, so activations are paired one-to-one, in order, by logic class, data type and start time; an
	 * activation replaced by another of the same kind therefore ends and starts. A paired activation in Current without a handle
	 * takes its partner's, so a handle stays valid across a correction.
	 *
	 * Movement callbacks (OnPreMovement / OnPostMovement) aren't fired. With bAsyncOnly, callbacks only fire for logic that
	 * SupportsAsync, for simulations that tick off the game thread.
	 */
	static UE_API void ApplyActivationChanges(const FMovementModifierInstanceGroup& Previous, const FMovementModifierInstanceGroup& Current, const TArray<TObjectPtr<UMovementModifierLogic>>& RegisteredLogic, const FMoverSimContext& SimContext, const FMoverTimeStep& TimeStep, const FMoverSyncState& SyncState, const FMoverAuxStateContext& AuxState, bool bAsyncOnly = false);

	/**
	 * True when some activations share a key (same logic class, data type and start time) and their number differs between
	 * Previous and Current, so ApplyActivationChanges can't tell which of them ended or started.
	 */
	static UE_API bool HasIndistinguishableActivationCountChange(const FMovementModifierInstanceGroup& Previous, const FMovementModifierInstanceGroup& Current);

	/**
	 * Removes active modifiers whose logic doesn't SupportsAsync, without deactivating them, and logs a warning for each. For
	 * simulations that tick off the game thread, which never activate such logic but can receive it bound in replicated state.
	 * Modifiers with no logic bound are kept.
	 */
	UE_API void RemoveModifiersWithoutAsyncSupport();

	/**
	 * Binds logic to active modifiers that have none, such as those received through replication. Modifiers whose logic
	 * can't be found among RegisteredLogic are removed, since they can't run.
	 */
	UE_API void ResolveMissingLogicObjects(const TArray<TObjectPtr<UMovementModifierLogic>>& RegisteredLogic);

	/** Fires the matching callback on every active modifier, in activation order. */
	UE_API void OnPreMovement(const FInstancedMovementModifierPreMovementParams& Params) const;
	UE_API void OnPostMovement(const FInstancedMovementModifierPostMovementParams& Params) const;

	UE_API void AddStructReferencedObjects(FReferenceCollector& Collector) const;
	UE_API void Reset();

	/** Compares which modifiers are present and their per-instance data, so an in-place data change counts as a change. */
	UE_API bool HasSameContents(const FMovementModifierInstanceGroup& Other) const;

	/** True when this group differs from the authority enough to warrant a correction. */
	UE_API bool ShouldReconcile(const FMovementModifierInstanceGroup& AuthorityGroup) const;

	UE_API void NetSerialize(FArchive& Ar, uint8 MaxNumModifiersToSerialize = MAX_uint8);

	UE_API FString ToSimpleString() const;

	const TArray<TSharedPtr<FMovementModifierInstance>>& GetActiveModifiers() const { return ActiveModifiers; }

private:
	/** Calls Func once for each shared activation key whose count differs between Previous and Current. */
	static void ForEachIndistinguishableActivationCountChange(const FMovementModifierInstanceGroup& Previous, const FMovementModifierInstanceGroup& Current,
		TFunctionRef<void(const FMovementModifierInstance& Key, int32 PreviousCount, int32 CurrentCount)> Func);

	/** Removes every active modifier ShouldCancel accepts, then calls OnDeactivated on each. Returns how many were removed. */
	int32 CancelMatchingModifiers(TFunctionRef<bool(const FMovementModifierInstance&)> ShouldCancel, const FInstancedMovementModifierDeactivatedParams& DeactivationParams);

	TArray<TSharedPtr<FMovementModifierInstance>> ActiveModifiers;
};

template<>
struct TStructOpsTypeTraits<FMovementModifierInstanceGroup> : public TStructOpsTypeTraitsBase2<FMovementModifierInstanceGroup>
{
	enum
	{
		WithCopy = true,
		WithIdenticalViaEquality = true,
		WithAddStructReferencedObjects = true
	};
};

#undef UE_API
