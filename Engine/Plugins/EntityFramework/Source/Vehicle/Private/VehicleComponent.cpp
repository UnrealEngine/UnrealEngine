// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "VehicleComponent.h"

#include "ActorEntityComponent.h"
#include "ActorEntitySubsystem.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "Entity.h"
#include "ReplicationEntityComponent.h"
#include "GameFramework/Actor.h"
#include "GameFramework/Controller.h"
#include "GameFramework/Pawn.h"
#include "TransformEntityComponent.h"
#include "UnrealEngine.h"
#include "VerseEvent.h"

#include "Engine/SkeletalMesh.h"
#include "MeshEntityComponent.h"

#include "Vehicles.vehicle_component.gen.ipp"

DEFINE_LOG_CATEGORY_STATIC(LogVehicleComponent, Log, All);

namespace verse
{
	VEHICLE_COMPONENT_IMPL();

	void vehicle_component::OnBeginSimulation()
	{
		Super::OnBeginSimulation();

		const bool bAuthority = HasAuthority();
		const bool bAlreadyPaired = (GetPairedVehicle() != nullptr);

		// no paired vehicle yet -> spawn one. or if vehicle already exists -> re-apply.
		// Clients never spawn; overrides arrive via relay replication.
		if (bAuthority && !bAlreadyPaired)
		{
			SpawnVehicleForEntity();
		}
		else
		{
			ApplyConfigToVehicle();
		}
	}

	void vehicle_component::OnEndSimulation()
	{
		// OnEndSimulation also fires on the BeginPlay re-parent move (EvaluateLevelEntities), which is NOT
		// real teardown -- guard against destroying the vehicle there. OnBeginSimulation re-adds it idempotently.
		const UWorld* World = GetWorld();
		const bool bRealTeardown = (World == nullptr) || World->bIsTearingDown;
		if (!bRealTeardown)
		{
			Super::OnEndSimulation();
			return;
		}

		DestroySpawnedVehicle();
		Super::OnEndSimulation();
	}

	void vehicle_component::OnUninitializing()
	{
		// Genuine removal / world teardown. NOT called on the BeginPlay re-parent move, so this is safe
		// to destroy here. double-covers world teardown with OnEndSimulation harmlessly.
		DestroySpawnedVehicle();
		Super::OnUninitializing();
	}

#if WITH_EDITOR
	void vehicle_component::OnTearDownForReInstantiation(TNotNull<UWorld*> InWorld)
	{
		// "Push Changes" re-instantiates the component graph without a world teardown, so
		// OnEndSimulation's bIsTearingDown guard would otherwise leak one vehicle per push.
		DestroySpawnedVehicle();
		Super::OnTearDownForReInstantiation(InWorld);
	}
#endif

	void vehicle_component::OnAddedToScene()
	{
		Super::OnAddedToScene();
		ApplyOverridesToVehicle(); // no-op until vehicle exists; re-applied from OnBeginSimulation
		bAddedToScene = true;
	}

	void vehicle_component::OnRemovingFromScene()
	{
		bAddedToScene = false;
		UnbindVehicleEvents(GetPairedVehicle()); // must unbind while vehicle is still resolvable
		Super::OnRemovingFromScene();
	}

	void vehicle_component::DestroySpawnedVehicle()
	{
		if (SpawnedVehicle != nullptr)
		{
			// Unbind before destruction so the helper's delegate bindings to this actor are removed
			UnbindVehicleEvents(SpawnedVehicle);
			if (IsValid(SpawnedVehicle))
			{
				SpawnedVehicle->Destroy();
			}
			SpawnedVehicle = nullptr;
		}
	}

	void vehicle_component::SpawnVehicleForEntity()
	{
		if (APawn* Existing = GetPairedVehicle())
		{
			ApplyConfigToVehicle();
			return;
		}
		if (SpawnedVehicle != nullptr)
		{
			DestroySpawnedVehicle();
		}

		UWorld* World = GetWorld();
		if (World == nullptr)
		{
			return;
		}

		const FString WorldTag = GetDebugStringForWorld(World);

		if (VehicleActorClass == nullptr)
		{
			// No authored class -- fall back to the subclass-nominated default.
			const FString DefaultClassPath = GetDefaultVehicleClassPath();
			if (!DefaultClassPath.IsEmpty())
			{
				VehicleActorClass = StaticLoadClass(APawn::StaticClass(), nullptr, *DefaultClassPath);
			}
		}

		if (VehicleActorClass == nullptr)
		{
			UE_LOGF(LogVehicleComponent, Warning, "%ls vehicle_component %ls: spawn aborted -- no vehicle class (default path '%ls')",
				*WorldTag, *GetNameSafe(this), *GetDefaultVehicleClassPath());
			return;
		}

		FTransform SpawnTransform = FTransform::Identity;
		const transform_component* TransformComp = Entity ? Entity->GetComponentByType<transform_component>() : nullptr;
		if (TransformComp)
		{
			SpawnTransform = TransformComp->GetGlobalFTransform();
		}

		// Deferred spawn: bind the entity as the vehicle's root ActorEntity BEFORE BeginPlay so the
		// interop sees our entity. SpawnActorDeferred->FinishSpawning is the local-auth SK spawn idiom.
		APawn* Vehicle = World->SpawnActorDeferred<APawn>(
			VehicleActorClass,
			SpawnTransform,
			/*Owner=*/nullptr,
			/*Instigator=*/nullptr,
			ESpawnActorCollisionHandlingMethod::AdjustIfPossibleButAlwaysSpawn);
		if (Vehicle == nullptr)
		{
			UE_LOGF(LogVehicleComponent, Warning, "%ls vehicle_component %ls: spawn aborted -- SpawnActorDeferred(%ls) returned null",
				*WorldTag, *GetNameSafe(this), *GetNameSafe(VehicleActorClass.Get()));
			return;
		}

		// bNetLoadOnClient=false forces a dynamic Iris spawn header
		Vehicle->bNetLoadOnClient = false;
		Vehicle->bNetStartup = false;
		Vehicle->SetReplicates(true);
		// Always-relevant: runtime-spawned vehicle must reach every client regardless of proximity
		// (UE-384828: prefab entities are removed on clients until relevant + replicated state arrives).
		Vehicle->bAlwaysRelevant = true;

		BindSpawnedVehicle(Vehicle);

		Vehicle->FinishSpawning(SpawnTransform);

		// BeginPlay can destroy the actor inside FinishSpawning, in which case nothing ever replicates.
		if (!IsValid(Vehicle) || Vehicle->IsActorBeingDestroyed())
		{
			UE_LOGF(LogVehicleComponent, Warning, "%ls vehicle_component %ls: %ls was destroyed during FinishSpawning",
				*WorldTag, *GetNameSafe(this), *GetNameSafe(VehicleActorClass.Get()));
		}
		else
		{
			UE_LOGF(LogVehicleComponent, Log, "%ls vehicle_component %ls: spawned %ls",
				*WorldTag, *GetNameSafe(this), *GetNameSafe(Vehicle));
		}

		SpawnedVehicle = Vehicle;

		ApplyConfigToVehicle();
	}

	void vehicle_component::ApplyConfigToVehicle()
	{
		ApplyOverridesToVehicle();
	}

	APawn* vehicle_component::GetPairedVehicle() const
	{
		return IsValid(SpawnedVehicle) ? SpawnedVehicle.Get() : nullptr;
	}

	bool vehicle_component::HasAuthority() const
	{
		if (const UWorld* World = GetWorld())
		{
			return World->GetNetMode() < NM_Client;
		}
		return false;
	}

	void vehicle_component::ReapplyIfAuthority()
	{
		if (bAddedToScene && HasAuthority())
		{
			ApplyOverridesToVehicle();
		}
	}

	void vehicle_component::ApplyOverridesToVehicle()
	{
		APawn* Vehicle = GetPairedVehicle();
		if (Vehicle == nullptr)
		{
			return;
		}

		BindVehicleEvents(Vehicle);

		if (HasAuthority())
		{
			if (UActorComponent* Relay = GetOrCreateConfigRelay(Vehicle))
			{
				ApplyConfigViaRelay(Relay);
			}
		}
	}

	USkeletalMesh* vehicle_component::ResolveBodyMeshOverride()
	{
		verse::mesh_component* MeshComp = Entity ? Entity->GetComponentByType<verse::mesh_component>() : nullptr;
		USkeletalMesh* NewBody = MeshComp ? Cast<USkeletalMesh>(MeshComp->GetUEAsset()) : nullptr;
		if (NewBody != nullptr && MeshComp != nullptr)
		{
			MeshComp->Disable(); // suppress sibling render to avoid double-displaying the body
		}
		return NewBody;
	}
}
