// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.


#include "MassCharacterComponent.h"

#include "Components/CapsuleComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "GameFramework/Character.h"
#include "Iris/IrisConstants.h"
#include "Iris/ReplicationSystem/ReplicationSystem.h"
#include "MassCharacterFragments.h"
#include "MassCharacterPawnConfigRegistry.h"
#include "MassCharacterSubsystem.h"
#include "Mass/EntityManager.h"
#include "MassEntitySubsystem.h"
#include "MassNetworkFragments.h"
#include "MassNetworkTypes.h"
#include "Net/Core/PushModel/PushModel.h"
#include "Net/Iris/ReplicationSystem/EngineReplicationBridge.h"
#include "Net/Iris/ReplicationSystem/ReplicationSystemUtil.h"
#include "Net/UnrealNetwork.h"

UMassCharacterComponent::UMassCharacterComponent()
{
	PrimaryComponentTick.bCanEverTick = false;

	SetIsReplicatedByDefault(true);
}

void UMassCharacterComponent::SetEntityHandle(const FMassEntityHandle NewHandle)
{
	CharacterEntityHandle = NewHandle;
	CurrentEntityState = EEntityState::EntityCreated;

#if UE_REPLICATION_COMPILE_SERVER_CODE
	if (IsNetSimulating())
	{
		return;
	}

	// A re-queued component that declined earlier can be accepted on re-evaluation.
	// Mass never hides an authority's own meshes, so they stay visible and bDeclinedMeshesShown keeps
	// saying so. Clients hand theirs back to Mass in OnRep_MassEntityDeclined.
	if (bMassEntityDeclined)
	{
		bMassEntityDeclined = false;
		MARK_PROPERTY_DIRTY_FROM_NAME(UMassCharacterComponent, bMassEntityDeclined, this);
	}

	if (const UMassEntitySubsystem* EntitySubsystem = UWorld::GetSubsystem<UMassEntitySubsystem>(GetWorld()))
	{
		const FMassEntityManager& EntityManager = EntitySubsystem->GetEntityManager();
		
		// Fetch NetID if it exists
		if (const FMassNetworkIDFragment* NetIDFragment = EntityManager.GetFragmentDataPtr<FMassNetworkIDFragment>(CharacterEntityHandle))
		{
			NetID = NetIDFragment->NetID;
			MARK_PROPERTY_DIRTY_FROM_NAME(UMassCharacterComponent, NetID, this);
		}
	}

	TryJoinIrisFilter();
#endif // UE_REPLICATION_COMPILE_SERVER_CODE
}

const FMassEntityHandle& UMassCharacterComponent::GetEntityHandle() const
{
	return CharacterEntityHandle;
}

void UMassCharacterComponent::ClearEntityHandle()
{
	ensureMsgf(!IrisFilterRefHandle.IsValid(), TEXT("%s cleared its entity while still on the Mass grid filter."), *GetNameSafe(GetOwner()));
	CharacterEntityHandle = FMassEntityManager::InvalidEntity;
	CurrentEntityState = EEntityState::None;
}

UMassCharacterComponent::EEntityState UMassCharacterComponent::GetCurrentState() const
{
	return CurrentEntityState;
}

void UMassCharacterComponent::SetPendingEntityCreation()
{
	CurrentEntityState = EEntityState::EntityPendingCreation;
	FrameQueuedForEntityCreation = GFrameCounter;
}

void UMassCharacterComponent::EntityCreationAborted()
{
	ensureMsgf(!IrisFilterRefHandle.IsValid(), TEXT("%s aborted entity creation while still on the Mass grid filter."), *GetNameSafe(GetOwner()));
	CurrentEntityState = EEntityState::None;
}

EMassEntityCreationDecision UMassCharacterComponent::GetEntityCreationDecision() const
{
	return EMassEntityCreationDecision::Create;
}

void UMassCharacterComponent::DeclineMassEntity([[maybe_unused]] TNotNull<UMassCharacterSubsystem*> CharacterSubsystem)
{
	CurrentEntityState = EEntityState::None;

#if UE_REPLICATION_COMPILE_SERVER_CODE
	// Marked first so clients that receive the pawn from now on get the decision in its initial state
	// and never hide its meshes. Clients that already have it get it through OnRep.
	bMassEntityDeclined = true;
	MARK_PROPERTY_DIRTY_FROM_NAME(UMassCharacterComponent, bMassEntityDeclined, this);

	LeaveIrisFilter(CharacterSubsystem);
#endif // UE_REPLICATION_COMPILE_SERVER_CODE

	OnMassEntityDeclined();
}

bool UMassCharacterComponent::HasDeclinedMassEntity() const
{
	return bMassEntityDeclined;
}

uint64 UMassCharacterComponent::GetFrameQueuedForEntityCreation() const
{
	return FrameQueuedForEntityCreation;
}

FMassEntityTemplateID UMassCharacterComponent::GetTemplateID() const
{
	return TemplateID;
}

FMassNetworkID UMassCharacterComponent::GetNetID() const
{
	return NetID;
}

void UMassCharacterComponent::TryJoinIrisFilter()
{
#if UE_REPLICATION_COMPILE_SERVER_CODE
	// The grid filter only ever decides what a server sends, so a simulated proxy has nothing to join.
	if (IsNetSimulating() || CurrentEntityState == EEntityState::None)
	{
		return;
	}

	// A declined pawn that is re-queued keeps replicating as a regular actor until it is actually
	// accepted, so that clients do not drop it and receive it again while it is re-evaluated.
	if (bMassEntityDeclined && CurrentEntityState == EEntityState::EntityPendingCreation)
	{
		return;
	}

	UReplicationSystem* ReplicationSystem = UE::Net::FReplicationSystemUtil::GetReplicationSystem(GetOwner());
	if (ReplicationSystem == nullptr)
	{
		return;
	}

	// A valid handle is what "replication has started for the owner" means, and it stays valid across a
	// component re-registration on a live actor. The call sites are triggers, not the condition.
	const UE::Net::FNetRefHandle OwnerRefHandle = GetOwnerNetRefHandle(ReplicationSystem);
	if (!OwnerRefHandle.IsValid())
	{
		return;
	}

	if (!IsIrisFilterInstalledOn(ReplicationSystem, OwnerRefHandle))
	{
		UMassCharacterSubsystem* CharacterSubsystem = UWorld::GetSubsystem<UMassCharacterSubsystem>(GetWorld());
		if (CharacterSubsystem != nullptr && CharacterSubsystem->TryRegisterForIrisFilter(GetOwner(), OwnerRefHandle, ReplicationSystem))
		{
			IrisFilterRefHandle = OwnerRefHandle;
			IrisFilterReplicationSystem = ReplicationSystem;

			// Until an entity exists nothing sets the owner's per-connection bits, and the owning
			// connection must still see its own pawn. The replication filter processor keeps this bit
			// set once the entity exists. An owner assigned while the entity is pending is only picked
			// up at entity creation.
			const uint32 OwningConnectionId = ReplicationSystem->GetOwningNetConnection(OwnerRefHandle);
			if (!CharacterEntityHandle.IsValid() && OwningConnectionId != UE::Net::InvalidConnectionId)
			{
				CharacterSubsystem->SetPawnReplicatedToConnection(OwnerRefHandle, OwningConnectionId, true);
			}
		}
	}

	// Populated even when the join failed, so the entity's data stays in step with its owner. The
	// fragment lives on the entity, so a component that gets a new entity needs it populated again.
	SetupPawnReplicationFilterFragment();
#endif // UE_REPLICATION_COMPILE_SERVER_CODE
}

void UMassCharacterComponent::LeaveIrisFilter([[maybe_unused]] TNotNull<UMassCharacterSubsystem*> CharacterSubsystem)
{
#if UE_REPLICATION_COMPILE_SERVER_CODE
	if (!IrisFilterRefHandle.IsValid())
	{
		return;
	}

	UReplicationSystem* ReplicationSystem = UE::Net::FReplicationSystemUtil::GetReplicationSystem(GetOwner());
	const UE::Net::FNetRefHandle OwnerRefHandle = ReplicationSystem != nullptr ? GetOwnerNetRefHandle(ReplicationSystem) : UE::Net::FNetRefHandle();
	const bool bInstalledOnCurrentHandle = IsIrisFilterInstalledOn(ReplicationSystem, OwnerRefHandle);
	IrisFilterRefHandle = UE::Net::FNetRefHandle();
	IrisFilterReplicationSystem.Reset();

	// The owner stopped replicating since the install, and the filter assignment went with its old handle.
	if (!bInstalledOnCurrentHandle)
	{
		return;
	}

	// The owner stays on the grid filter, which distance-culls it like any spatially filtered actor,
	// but no entity is left to drive its per-connection bit.
	CharacterSubsystem->SetPawnAlwaysReplicated(OwnerRefHandle);
#endif // UE_REPLICATION_COMPILE_SERVER_CODE
}

bool UMassCharacterComponent::IsIrisFilterInstalledOn(const UReplicationSystem* ReplicationSystem, UE::Net::FNetRefHandle OwnerRefHandle) const
{
	// Handle equality compares ids only, and a recreated replication system reuses them.
	return IrisFilterRefHandle.IsValid()
		&& IrisFilterRefHandle == OwnerRefHandle
		&& IrisFilterReplicationSystem.Get() == ReplicationSystem;
}

UE::Net::FNetRefHandle UMassCharacterComponent::GetOwnerNetRefHandle(const UReplicationSystem* ReplicationSystem) const
{
	const UEngineReplicationBridge* Bridge = Cast<UEngineReplicationBridge>(ReplicationSystem->GetReplicationBridge());
	return Bridge != nullptr ? Bridge->GetReplicatedRefHandle(GetOwner()) : UE::Net::FNetRefHandle();
}

bool UMassCharacterComponent::UpdateCosmeticsReadyState()
{
	if (CurrentCosmeticsState <= EMassCharacterCosmeticsState::Loading)
	{
		return false;
	}
	if (CurrentCosmeticsState >= EMassCharacterCosmeticsState::Ready)
	{
		return true;
	}

	// If we got here, then CurrentCosmeticsState == EMassCharacterCosmeticsState::Waiting
	
	// Wait a few frames for SKM stabilization
	constexpr uint32 FrameCountDelayForCosmetics = 5;
	if (GFrameCounter - FrameCosmeticsInitialized > FrameCountDelayForCosmetics)
	{
		CurrentCosmeticsState = EMassCharacterCosmeticsState::Ready;
		return true;
	}
	return false;
}

void UMassCharacterComponent::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	Super::EndPlay(EndPlayReason);
	
#if UE_REPLICATION_COMPILE_CLIENT_CODE
	UWorld* World = GetWorld();
	if (World && World->bIsTearingDown)
	{
		// no need to Unregister during world teardown
		return;
	}
	
	if (UMassCharacterSubsystem* CharacterSubsystem = UWorld::GetSubsystem<UMassCharacterSubsystem>(World))
	{
		CharacterSubsystem->NotifyCharacterComponentDestroyed(this);
	}
#endif // UE_REPLICATION_COMPILE_CLIENT_CODE
}

void UMassCharacterComponent::OnRegister()
{
	Super::OnRegister();

	if (IsNetSimulating())
	{
		if (NetID.IsValid())
		{
			// Make sure we register the replicated component if we already have a valid NetID
			OnRep_NetID();
			return;
		}
	}

	if (IsRunningCommandlet() || IsRunningCookCommandlet() || UE::GetIsCookerLoadingPackage())
	{
		// ignore, we're not doing any registration while cooking or running a commandlet
		return;
	}

	if (GetOuter() == nullptr || GetOuter()->HasAnyFlags(RF_ClassDefaultObject | RF_ArchetypeObject) || HasAnyFlags(RF_ArchetypeObject))
	{
		return;
	}

	UWorld* World = GetWorld();
	if (World == nullptr || World->WorldType == EWorldType::None || World->WorldType == EWorldType::Inactive
#if WITH_EDITOR
		|| World->IsPreviewWorld() || World->IsGameWorld() == false
#endif // WITH_EDITOR
		)
	{
		// we don't care about preview worlds. Those are transient, temporary worlds like the one created when opening a BP editor.
		return;
	}

	// Authored CDO state wins; otherwise resolve via the pawn-class registry (the path used when the
	// component is injected at runtime instead of being baked into a BP class).
	if (EntityConfigAsset == nullptr)
	{
		if (AActor* Owner = GetOwner())
		{
			EntityConfigAsset = FMassCharacterPawnConfigRegistry::FindForPawnClass(Owner->GetClass());
		}
	}

	UMassCharacterSubsystem* CharacterSubsystem = UWorld::GetSubsystem<UMassCharacterSubsystem>(GetWorld());
	if (ensureMsgf(CharacterSubsystem, TEXT("Unable to find UMassCharacterSubsystem instance. Make sure the world is initialized")))
	{
		TemplateID = CharacterSubsystem->RegisterCharacterComponent(this);
	}

#if UE_REPLICATION_COMPILE_SERVER_CODE
	// Covers registration on an owner that is already replicating (re-registration, or a component
	// added at runtime), where no replication-started callback follows.
	TryJoinIrisFilter();
#endif // UE_REPLICATION_COMPILE_SERVER_CODE
}

void UMassCharacterComponent::OnUnregister()
{
	Super::OnUnregister();

	UWorld* World = GetWorld();
	if (World && World->bIsTearingDown)
	{
		// no need to Unregister during world teardown
		return;
	}

	UMassCharacterSubsystem* CharacterSubsystem = UWorld::GetSubsystem<UMassCharacterSubsystem>(World);
	if (CharacterSubsystem == nullptr)
	{
		return;
	}

#if UE_REPLICATION_COMPILE_SERVER_CODE
	LeaveIrisFilter(CharacterSubsystem);
#endif // UE_REPLICATION_COMPILE_SERVER_CODE

	CharacterSubsystem->UnregisterCharacterComponent(this);
}

void UMassCharacterComponent::OnReplicationStartedForIris(const FOnReplicationStartedParams& OnReplicationStartedParams)
{
	Super::OnReplicationStartedForIris(OnReplicationStartedParams);
	
#if UE_REPLICATION_COMPILE_SERVER_CODE
	TryJoinIrisFilter();
#endif
}

void UMassCharacterComponent::OnStopReplicationForIris(const FOnStopReplicationParams& OnStopReplicationParams)
{
	InvalidateReplicationFilterFragment();
	
	Super::OnStopReplicationForIris(OnStopReplicationParams);
}

void UMassCharacterComponent::SetupPawnReplicationFilterFragment() const
{
	if (!CharacterEntityHandle.IsValid())
	{
		return;
	}
	
	if (const UMassEntitySubsystem* EntitySubsystem = UWorld::GetSubsystem<UMassEntitySubsystem>(GetWorld()))
	{
		const FMassEntityManager& EntityManager = EntitySubsystem->GetEntityManager();
		if (FMassCharacterPawnReplicationFilterFragment* ReplicationFilterFragment = EntityManager.GetFragmentDataPtr<FMassCharacterPawnReplicationFilterFragment>(CharacterEntityHandle))
		{
			if (const UReplicationSystem* ReplicationSystem = UE::Net::FReplicationSystemUtil::GetReplicationSystem(GetOwner()))
			{
				if (const UEngineReplicationBridge* Bridge = Cast<UEngineReplicationBridge>(ReplicationSystem->GetReplicationBridge()))
				{
					const UE::Net::FNetRefHandle ReplicatedHandle = Bridge->GetReplicatedRefHandle(GetOwner());
					if (ReplicatedHandle.IsValid())
					{
						ReplicationFilterFragment->NetRefHandle = ReplicatedHandle;

						// Actors with no net owner (every NPC) report InvalidConnectionId, which is 0.
						// Translate it here so the stored value can never compare equal to a connection id.
						const uint32 OwningConnection = ReplicationSystem->GetOwningNetConnection(ReplicationFilterFragment->NetRefHandle);
						ReplicationFilterFragment->OwningConnectionId = (OwningConnection == UE::Net::InvalidConnectionId)
							? FMassCharacterPawnReplicationFilterFragment::NoOwningConnectionId
							: OwningConnection;
						ReplicationFilterFragment->PawnSpawnTime.Reset();

						if (const ACharacter* OwnerCharacter = Cast<ACharacter>(GetOwner()))
						{
							if (const UCapsuleComponent* Capsule = OwnerCharacter->GetCapsuleComponent())
							{
								ReplicationFilterFragment->CapsuleHalfHeight = Capsule->GetScaledCapsuleHalfHeight();
								ReplicationFilterFragment->CapsuleRadius = Capsule->GetScaledCapsuleRadius();
							}
						}
					}
				}
			}
		}
	}
}

void UMassCharacterComponent::InvalidateReplicationFilterFragment() const
{
	if (!CharacterEntityHandle.IsValid())
	{
		return;
	}
	
	if (const UMassEntitySubsystem* EntitySubsystem = UWorld::GetSubsystem<UMassEntitySubsystem>(GetWorld()))
	{
		const FMassEntityManager& EntityManager = EntitySubsystem->GetEntityManager();
		if (FMassCharacterPawnReplicationFilterFragment* ReplicationFilterFragment = EntityManager.GetFragmentDataPtr<FMassCharacterPawnReplicationFilterFragment>(CharacterEntityHandle))
		{
			ReplicationFilterFragment->NetRefHandle = UE::Net::FNetRefHandle();
			ReplicationFilterFragment->OwningConnectionId = FMassCharacterPawnReplicationFilterFragment::NoOwningConnectionId;
			ReplicationFilterFragment->PawnSpawnTime.Reset();
		}
	}
}

void UMassCharacterComponent::OnRep_NetID()
{
#if UE_REPLICATION_COMPILE_CLIENT_CODE
	if (UMassCharacterSubsystem* CharacterSubsystem = UWorld::GetSubsystem<UMassCharacterSubsystem>(GetWorld()))
	{
		CharacterSubsystem->NotifyCharacterComponentReplicated(this);
	}
#endif // UE_REPLICATION_COMPILE_CLIENT_CODE
}

void UMassCharacterComponent::OnRep_MassEntityDeclined()
{
	if (bMassEntityDeclined)
	{
		OnMassEntityDeclined();
	}
	else if (bDeclinedMeshesShown)
	{
		// Accepted after a decline: hide the meshes and hand them back to Mass, which reveals the pawn
		// again once it is promoted and its cosmetics are ready. Applied directly because the cosmetics
		// state may have reached Ready while the meshes were shown, and a Hidden request would then
		// see no change to make.
		bDeclinedMeshesShown = false;
		if (CurrentCosmeticsState == EMassCharacterCosmeticsState::Visible)
		{
			CurrentCosmeticsState = EMassCharacterCosmeticsState::Ready;
		}
		ApplySkeletalMeshVisibility(/*bVisible=*/false, /*bShouldTick=*/false);
	}
}

void UMassCharacterComponent::OnMassEntityDeclined()
{
	SetSkeletalMeshVisibility(EMassCharacterSkeletalMeshVisibility::Visible);
}

void UMassCharacterComponent::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);

	FDoRepLifetimeParams SharedParams;
	SharedParams.bIsPushBased = true;
	DOREPLIFETIME_WITH_PARAMS_FAST(UMassCharacterComponent, NetID, SharedParams);
	DOREPLIFETIME_WITH_PARAMS_FAST(UMassCharacterComponent, bMassEntityDeclined, SharedParams);
}

void UMassCharacterComponent::SetSkeletalMeshVisibility(EMassCharacterSkeletalMeshVisibility NewVisibility)
{
	const bool bVisible = NewVisibility == EMassCharacterSkeletalMeshVisibility::Visible;
	const bool bShouldTick = NewVisibility >= EMassCharacterSkeletalMeshVisibility::TickOnly;

	if (bMassEntityDeclined)
	{
		// A declined pawn has no Mass instance, so its own meshes are its only visual whatever a
		// subclass asks for. They show before cosmetics are ready; the cosmetics state keeps tracking
		// loading so that a later accept starts from the real state.
		if (!bVisible || bDeclinedMeshesShown)
		{
			return;
		}
		bDeclinedMeshesShown = true;
		if (CurrentCosmeticsState >= EMassCharacterCosmeticsState::Ready)
		{
			CurrentCosmeticsState = EMassCharacterCosmeticsState::Visible;
		}
	}
	else
	{
		// If we're not ready, do not try to make things visible
		if (bVisible && CurrentCosmeticsState < EMassCharacterCosmeticsState::Ready)
		{
			return;
		}

		// Only mess with current state if we're already ready
		if (CurrentCosmeticsState >= EMassCharacterCosmeticsState::Ready)
		{
			EMassCharacterCosmeticsState NewCosmeticsState = bVisible ? EMassCharacterCosmeticsState::Visible : EMassCharacterCosmeticsState::Ready;
			if (NewCosmeticsState == CurrentCosmeticsState)
			{
				return;
			}
			CurrentCosmeticsState = NewCosmeticsState;
		}
	}

	ApplySkeletalMeshVisibility(bVisible, bShouldTick);
}

void UMassCharacterComponent::ApplySkeletalMeshVisibility(bool bVisible, bool bShouldTick)
{
	// Actually toggle the current visible state for all SKMs
	if (ACharacter* OwningPlayerPawn = Cast<ACharacter>(GetOwner()))
	{
		// We explicitly leave the original root mesh ticking to make sure root motion and such still work
		OwningPlayerPawn->GetMesh()->bNoSkeletonUpdate = !bShouldTick;
	
		TInlineComponentArray<USceneComponent*> ComponentStack;
		ComponentStack.Append(OwningPlayerPawn->GetMesh()->GetAttachChildren());

		while (ComponentStack.Num() > 0)
		{
			if (USceneComponent* const CurrentComp = ComponentStack.Pop(EAllowShrinking::No))
			{
				ComponentStack.Append(CurrentComp->GetAttachChildren());

				if (USkeletalMeshComponent* SkeletalMeshComponent = Cast<USkeletalMeshComponent>(CurrentComp))
				{
					SkeletalMeshComponent->bNoSkeletonUpdate = !bShouldTick;
					SkeletalMeshComponent->SetComponentTickEnabled(bShouldTick);
					SkeletalMeshComponent->SetReceivesDecals(bVisible);

					CurrentComp->SetVisibility(bVisible, false);
					CurrentComp->MarkRenderStateDirty();	
				}			
			}
		}
	}
}

bool UMassCharacterComponent::IsSkeletalMeshVisible() const
{
	return bDeclinedMeshesShown || CurrentCosmeticsState == EMassCharacterCosmeticsState::Visible;
}
