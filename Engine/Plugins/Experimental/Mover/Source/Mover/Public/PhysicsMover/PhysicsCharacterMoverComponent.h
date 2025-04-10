// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "DefaultMovementSet/CharacterMoverComponent.h"
#include "PhysicsCharacterMoverComponent.generated.h"


UCLASS(BlueprintType, Blueprintable, meta = (BlueprintSpawnableComponent))
class MOVER_API UPhysicsCharacterMoverComponent : public UCharacterMoverComponent
{
	GENERATED_BODY()

public:

	UPhysicsCharacterMoverComponent();
	
	virtual void BeginPlay() override;

	// Internal Queries on Sync State ////////////

	// Find movement modifier by it's handle. Returns nullptr if the modifier couldn't be found
	const FMovementModifierBase* FindMovementModifier_Internal(const FMoverSyncState& SyncState, const FMovementModifierHandle& ModifierHandle) const;

	// Find movement modifier by type (returns the first modifier it finds). Returns nullptr if the modifier couldn't be found
	const FMovementModifierBase* FindMovementModifierByType_Internal(const FMoverSyncState& SyncState, const UScriptStruct* DataStructType) const;

	// Find a movement modifier of a specific type in this components movement modifiers. If not found, null will be returned.
	template <typename ModifierT = FMovementModifierBase UE_REQUIRES(std::is_base_of_v<FMovementModifierBase, ModifierT>)>
	const ModifierT* FindMovementModifierByType_Internal(const FMoverSyncState& SyncState) const { return static_cast<const ModifierT*>(FindMovementModifierByType_Internal(SyncState, ModifierT::StaticStruct())); }

	// Check Mover systems for a gameplay tag.
	bool HasGameplayTag_Internal(const FMoverSyncState& SyncState, FGameplayTag TagToFind, bool bExactMatch) const;

	// Check if crouching is allowed
	virtual bool CanCrouch_Internal(const FMoverSyncState& SyncState) { return true; }

	// Perform crouch on actor
	void Crouch_Internal(const FMoverSyncState& SyncState);
	
	// Perform uncrouch on actor
	void UnCrouch_Internal(const FMoverSyncState& SyncState);

protected:

	UFUNCTION()
	virtual void OnMoverPreMovement(const FMoverTimeStep& TimeStep, const FMoverInputCmdContext& InputCmd, const FMoverSyncState& SyncState, const FMoverAuxStateContext& AuxState);

	UFUNCTION()
	virtual void OnMoverPostSimulationTick(const FMoverTimeStep& TimeStep);

	virtual void OnMoverPreSimulationTick(const FMoverTimeStep& TimeStep, const FMoverInputCmdContext& InputCmd) override {};

private:

	// Keeps track of post processing that needs to take place on the game thread, after the stance is processed in the simulation tick.
	bool bStancePostProcessed = false;
};
