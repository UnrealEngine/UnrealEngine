// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "MassEntityConfigAsset.h"
#include "Mass/EntityHandle.h"
#include "MassEntityTemplate.h"
#include "MassCommonTypes.h"
#include "Components/ActorComponent.h"
#include "Iris/ReplicationSystem/NetRefHandle.h"
#include "Misc/NotNull.h"
#include "UObject/WeakObjectPtrTemplates.h"

#include "MassCharacterComponent.generated.h"

#define UE_API MASSCHARACTERSRUNTIME_API

class UMassCharacterSubsystem;
class UReplicationSystem;

UENUM()
enum class EMassCharacterSkeletalMeshVisibility : uint8
{
	Hidden,
	TickOnly,
	Visible
};
UENUM()
enum class EMassCharacterCosmeticsState
{
	Loading,
	Waiting,
	Ready,
	Visible
};

/** What UMassCharacterComponent::GetEntityCreationDecision wants done with a component. */
enum class EMassEntityCreationDecision : uint8
{
	/** Create the Mass entity now. */
	Create,
	/** Keep the component queued and ask again next phase. */
	Defer,
	/** Never create an entity; the owner replicates as a regular actor. */
	Decline,
};

/**
 * Used to create a server side Mass representation of a character Pawn. The Mass entity created by this can then be replicated to clients
 * and used to generate lightweight remote character representations.
 */
UCLASS(MinimalAPI, Blueprintable, ClassGroup = Mass)
class UMassCharacterComponent : public UActorComponent
{
	GENERATED_BODY()

public:

	UE_API UMassCharacterComponent();

	UPROPERTY(EditAnywhere, Category = "Mass")
	TObjectPtr<const UMassEntityConfigAsset> EntityConfigAsset;

	const FMassEntityHandle& GetEntityHandle() const;

	enum class EEntityState : uint8
	{
		None,
		EntityPendingCreation,
		EntityCreated,
	};

	UE_API EEntityState GetCurrentState() const;

	/** Server-side. Asked at registration and then at least once every processing phase while deferred,
	 *  so it must return the same answer within a phase and have no side effects: it runs while the
	 *  subsystem iterates its pending queues.
	 *  - Defer while the owner is still receiving data the entity needs at creation. A deferred owner
	 *    reaches only its owning connection, for at most mass.characters.MaxEntityCreationWaitFrames,
	 *    after which the entity is created anyway. A previously declined owner keeps replicating as it
	 *    did while it is deferred again.
	 *  - Decline to keep the owner out of the Mass system. An owner that never joined the Mass grid
	 *    filter keeps the filter Iris gave it; one that already joined stays on the grid filter, only
	 *    distance-culled. */
	UE_API virtual EMassEntityCreationDecision GetEntityCreationDecision() const;

	/** True when the server declined a Mass entity for this component, by a Decline decision or because its
	 *  entity template is no longer registered, so the pawn's own meshes are its only visual. Replicated. */
	UE_API bool HasDeclinedMassEntity() const;

	uint64 GetFrameQueuedForEntityCreation() const;

	// Only valid after registration
	FMassEntityTemplateID GetTemplateID() const;
	UE_API FMassNetworkID GetNetID() const;

	bool UpdateCosmeticsReadyState();
	UE_API virtual void SetSkeletalMeshVisibility(EMassCharacterSkeletalMeshVisibility NewVisibility);
	bool IsSkeletalMeshVisible() const;

	UE_API virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

protected:
	UE_API virtual void OnRegister() override;
	UE_API virtual void OnUnregister() override;
	UE_API virtual void OnReplicationStartedForIris(const FOnReplicationStartedParams&) override;
	UE_API virtual void OnStopReplicationForIris(const FOnStopReplicationParams&) override;

	/** Called when the entity is declined, on the server and on clients when the decision arrives. The
	 *  default shows the pawn's own meshes, since there is no Mass instance to hand off from; the
	 *  cosmetics state keeps tracking loading, so a later accept starts from the real state. On the
	 *  server it can run while UMassCharacterSubsystem iterates its pending queues, so an override must
	 *  not register or unregister character components. It also runs when the entity template is no
	 *  longer registered, so an override cannot assume GetEntityCreationDecision returned Decline. */
	UE_API virtual void OnMassEntityDeclined();

	EMassCharacterCosmeticsState CurrentCosmeticsState = EMassCharacterCosmeticsState::Loading;
	uint64 FrameCosmeticsInitialized = 0;
	
private:
	friend class UMassCharacterSubsystem;

	void SetupPawnReplicationFilterFragment() const;
	void InvalidateReplicationFilterFragment() const;

	/** Shows or hides the owner's skeletal meshes, without consulting or changing the cosmetics state. */
	void ApplySkeletalMeshVisibility(bool bVisible, bool bShouldTick);

	/** Server-side, called by UMassCharacterSubsystem for a Decline decision or when the component's entity template is no longer registered. */
	void DeclineMassEntity(TNotNull<UMassCharacterSubsystem*> CharacterSubsystem);

	// Entity lifecycle, driven by UMassCharacterSubsystem. ClearEntityHandle and EntityCreationAborted
	// only run after LeaveIrisFilter.
	void SetEntityHandle(const FMassEntityHandle NewHandle);
	void ClearEntityHandle();
	void SetPendingEntityCreation();
	void EntityCreationAborted();

	/** Server-side. Installs the Mass grid filter once the owner has an Iris handle and an entity
	 *  exists or is queued, so the owner is not sent as a full pawn while its entity is pending.
	 *  Idempotent, and safe to call from any trigger in any order. */
	void TryJoinIrisFilter();

	/** Server-side. When this component installed the Mass grid filter on the owner's current Iris
	 *  handle, marks the owner always replicated on it so it is not denied to every connection once
	 *  there is no entity behind it. */
	void LeaveIrisFilter(TNotNull<UMassCharacterSubsystem*> CharacterSubsystem);

	/** The owner's current Iris handle, or an invalid handle when it is not replicating. */
	UE::Net::FNetRefHandle GetOwnerNetRefHandle(const UReplicationSystem* ReplicationSystem) const;

	/** True when the grid filter was installed on OwnerRefHandle in ReplicationSystem. */
	bool IsIrisFilterInstalledOn(const UReplicationSystem* ReplicationSystem, UE::Net::FNetRefHandle OwnerRefHandle) const;

private:
	FMassEntityHandle CharacterEntityHandle;
	FMassEntityTemplateID TemplateID;

	UPROPERTY(ReplicatedUsing = OnRep_NetID)
	FMassNetworkID NetID;
	
	EEntityState CurrentEntityState = EEntityState::None;

	// Frame on which this component entered the subsystem's pending queue. Drives the readiness
	// timeout so a component whose owner never becomes ready still gets an entity.
	uint64 FrameQueuedForEntityCreation = 0;

	// The owner Iris handle and replication system the grid filter was installed on, invalid when not
	// installed. Compared against the owner's current ones rather than tracked as a flag, because a
	// handle that has gone away took its filter assignment with it.
	UE::Net::FNetRefHandle IrisFilterRefHandle;
	TWeakObjectPtr<const UReplicationSystem> IrisFilterReplicationSystem;

	UPROPERTY(ReplicatedUsing = OnRep_MassEntityDeclined)
	bool bMassEntityDeclined = false;

	// Set once a declined pawn's meshes are shown regardless of CurrentCosmeticsState, which keeps
	// tracking cosmetics loading for a later accept. Cleared when a client hands the meshes back to Mass.
	// The authority keeps it, since Mass never hides the authority's meshes.
	bool bDeclinedMeshesShown = false;

	UFUNCTION()
	UE_API void OnRep_NetID();

	UFUNCTION()
	UE_API void OnRep_MassEntityDeclined();
};

#undef UE_API
