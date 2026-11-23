// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MovementModifierLogic.h"
#include "MoverTestInstancedModifiers.generated.h"

/**
 * Records instanced modifier callback activity for test assertions. Owned by the logic object, which every activation of that
 * logic shares, so the counts stay observable however often the sync state clones the activations' data.
 */
struct FTestInstancedModifierCallLog
{
	int32 RegisteredCount = 0;
	int32 UnregisteredCount = 0;
	int32 ActivationCount = 0;
	int32 DeactivationCount = 0;
	int32 PreMovementCount = 0;
	int32 PostMovementCount = 0;
	int32 ContextSimulationCallCount = 0;
	TArray<int32> PreMovementServerFrames;

	/** Active instanced modifier counts seen by the last activation / deactivation, in the output and starting sync states. */
	int32 LastActivationOutputModifierCount = INDEX_NONE;
	int32 LastActivationStartingModifierCount = INDEX_NONE;
	int32 LastDeactivationOutputModifierCount = INDEX_NONE;

	/** The activation's StartSimTimeMs as seen from inside the last OnActivated. */
	double LastActivationStartSimTimeMs = -1.0;
};

/** Per-activation data for the test modifier. */
USTRUCT()
struct FTestSimpleModifierData : public FMovementModifierInstancedData
{
	GENERATED_BODY()

	virtual FMovementModifierInstancedData* Clone() const override { return new FTestSimpleModifierData(*this); }
	virtual UScriptStruct* GetScriptStruct() const override { return StaticStruct(); }
	virtual bool operator==(const FMovementModifierInstancedData& Other) const override;
	virtual void NetSerialize(FArchive& Ar) override;

	/** Incremented from OnPreMovement, proving per-instance data is mutable and survives into the sync state. */
	UPROPERTY()
	int32 PreMovementTickCount = 0;

	/**
	 * Reported by UTestSimpleModifier::GetGameplayTags, so tags can differ between activations of the same logic. Not
	 * replicated or compared, so serialization tests don't depend on resolving gameplay tags by name.
	 */
	UPROPERTY()
	FGameplayTag GrantedTag;
};

/**
 * Data subtype used to verify that a derived instance data struct is accepted where its parent is expected.
 * Queue validation uses IsChildOf rather than exact type equality.
 */
USTRUCT()
struct FTestDerivedModifierData : public FTestSimpleModifierData
{
	GENERATED_BODY()

	virtual FMovementModifierInstancedData* Clone() const override { return new FTestDerivedModifierData(*this); }
	virtual UScriptStruct* GetScriptStruct() const override { return StaticStruct(); }
};

/** Test logic that records every simulation callback it receives. */
UCLASS()
class UTestSimpleModifier : public UMovementModifierLogic
{
	GENERATED_BODY()

public:
	UTestSimpleModifier();

	virtual void OnRegistered(const FInstancedMovementModifierRegistrationParams& Params) override;
	virtual void OnUnregistered(const FInstancedMovementModifierRegistrationParams& Params) override;
	virtual void OnActivated(const FInstancedMovementModifierActivatedParams& Params) override;
	virtual void OnDeactivated(const FInstancedMovementModifierDeactivatedParams& Params) override;
	virtual void OnPreMovement(const FInstancedMovementModifierPreMovementParams& Params) override;
	virtual void OnPostMovement(const FInstancedMovementModifierPostMovementParams& Params) override;

	/** Overrides only GetGameplayTags, so tag queries exercise the base HasGameplayTag that answers from it. */
	virtual void GetGameplayTags(const FMovementModifierInstancedData& InstanceData, FGameplayTagContainer& InOutTags) const override;

	TSharedPtr<FTestInstancedModifierCallLog> CallLog;
};

/** Test logic that declares its callbacks safe to run off the game thread. */
UCLASS()
class UTestAsyncModifier : public UTestSimpleModifier
{
	GENERATED_BODY()

public:
	virtual bool SupportsAsync() const override { return true; }
};

/** Per-activation data for UTestSpeedModifier. */
USTRUCT()
struct FTestSpeedModifierData : public FMovementModifierInstancedData
{
	GENERATED_BODY()

	virtual FMovementModifierInstancedData* Clone() const override { return new FTestSpeedModifierData(*this); }
	virtual UScriptStruct* GetScriptStruct() const override { return StaticStruct(); }
	virtual bool operator==(const FMovementModifierInstancedData& Other) const override;
	virtual void NetSerialize(FArchive& Ar) override;

	/** Added to UMoveForwardMode's speed while this activation is active, in cm/s. */
	UPROPERTY()
	float MaxSpeedBonus = 0.0f;
};

/**
 * Test logic that adds to the test object's max speed. It has no callbacks: UMoveForwardMode reads the bonus from the active
 * activations in its starting sync state, so the effect is a pure function of state and rolls back with it.
 */
UCLASS()
class UTestSpeedModifier : public UMovementModifierLogic
{
	GENERATED_BODY()

public:
	UTestSpeedModifier();

	/** Returns the sum of MaxSpeedBonus over the active activations in Modifiers that use this logic. */
	static float SumMaxSpeedBonus(const FMovementModifierInstanceGroup& Modifiers);
};

/** Test data with a broken Clone() that returns null, for checking that requests carrying it are rejected rather than crashing. */
USTRUCT()
struct FTestNullCloneModifierData : public FTestSimpleModifierData
{
	GENERATED_BODY()

	virtual FMovementModifierInstancedData* Clone() const override { return nullptr; }
	virtual UScriptStruct* GetScriptStruct() const override { return StaticStruct(); }
};
