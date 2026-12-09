// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Component.h"
#include "Templates/SubclassOf.h"

#include "Vehicles.vehicle_component.gen.h"

#define UE_API VEHICLE_API

class APawn;
class UActorComponent;
class USkeletalMesh;

namespace verse
{
	// Scene-graph component that pairs an entity with a spawned APawn vehicle. Owns the vehicle
	// lifecycle (spawn/destroy), config-override relay, and event-binding hooks.
	class vehicle_component : public component
	{
		VEHICLE_COMPONENT_DEF();

	protected:
		// Spawn/teardown is tied to SIMULATION (not scene add/remove)
		UE_API virtual void OnBeginSimulation() override;
		UE_API virtual void OnEndSimulation() override;

		// Fires on genuine removal (real entity removal, world teardown, hot-reload "Push Changes") but NOT
		// on the BeginPlay re-parent move -- so vehicle reclaim is safe here without leaking on moves.
		UE_API virtual void OnUninitializing() override;
#if WITH_EDITOR
		UE_API virtual void OnTearDownForReInstantiation(TNotNull<UWorld*> InWorld) override;
#endif

		UE_API virtual void OnAddedToScene() override;
		UE_API virtual void OnRemovingFromScene() override;

	public:
		// The vehicle this component drives. Null until spawned.
		UE_API APawn* GetPairedVehicle() const;

		// Base = none; concrete vehicle subclass overrides to supply the default BP class path.
		virtual FString GetDefaultVehicleClassPath() const { return TEXT(""); }

		// Bind events, then get-or-create a relay component and push the config payload through it.
		UE_API virtual void ApplyOverridesToVehicle();

	public:
		// Calls ApplyOverridesToVehicle() if added to scene and running as server authority; no-op otherwise.
		UE_API void ReapplyIfAuthority();

	protected:
		// Resolves the creator body-mesh override from a sibling mesh_component (also disables that
		// sibling's render). Returns null when nothing is authored.
		UE_API USkeletalMesh* ResolveBodyMeshOverride();

		UE_API bool HasAuthority() const;

		virtual void BindVehicleEvents(APawn* Vehicle) {}
		virtual void UnbindVehicleEvents(APawn* Vehicle) {}

		virtual UActorComponent* GetOrCreateConfigRelay(APawn* Vehicle) { return nullptr; }
		virtual void ApplyConfigViaRelay(UActorComponent* Relay) {}

		// Called once, right after the vehicle actor is spawned but before FinishSpawning. Base = no-op;
		// a game-specific override binds the Verse entity to the actor via its interop subsystem and/or
		// tweaks native actor components. Kept virtual rather than inline in SpawnVehicleForEntity so this
		// class has no dependency on any specific game's actor-entity interop or component types.
		virtual void BindSpawnedVehicle(APawn* Vehicle) {}

		// True between OnAddedToScene and OnRemovingFromScene; gates ReapplyIfAuthority.
		bool bAddedToScene = false;

	private:
		UE_API void DestroySpawnedVehicle();
		UE_API void SpawnVehicleForEntity();
		UE_API void ApplyConfigToVehicle();

		UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Vehicle", meta = (AllowPrivateAccess = "true"))
		TSubclassOf<APawn> VehicleActorClass;

		UPROPERTY(Transient)
		TObjectPtr<APawn> SpawnedVehicle;
	};
}

#undef UE_API
