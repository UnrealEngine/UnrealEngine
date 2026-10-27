// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Cadence/CadenceStateCacheSubsystem.h"
#include "Delegates/IDelegateInstance.h"
#include "Subsystems/WorldSubsystem.h"
#include "UObject/WeakObjectPtr.h"

#include "CadenceSceneGraphSubsystem.generated.h"

class APlayerController;
class UCadenceInputSubsystem;
class UCadenceSubsystem;
class UInputAction;
enum class ETriggerEvent : uint8;
struct FCadenceInputEntry;
struct FTickFunction;

/** Tracking provider for every SceneGraph entity a player possesses, on the server (so its transform is frame-stamped) and on clients (so it is captured, compared and rewound). Kinematic entities only: an entity whose body Chaos simulates is rewound by the physics resim. Polled, because a client learns of possession only through the replicated possessable Agent. */
UCLASS()
class UCadenceSceneGraphSubsystem : public UTickableWorldSubsystem, public ICadenceTrackingProvider
{
	GENERATED_BODY()

public:
	//~ Begin UWorldSubsystem / FTickableGameObject interface
	virtual bool DoesSupportWorldType(const EWorldType::Type WorldType) const override;
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;
	virtual void Tick(float DeltaTime) override;
	virtual TStatId GetStatId() const override;
	//~ End interface

	//~ Begin ICadenceTrackingProvider interface
	virtual void GatherTracked_GameThread(UWorld& World, TArray<FCadenceTrackedCandidate>& OutCandidates) override;
	//~ End interface

private:
	/** Hands the entity framework's PrePhysics phase to Cadence's after-local-input ordering: otherwise an input-driven move lands after that frame's transform-to-body push, one frame behind the server, which fires input before the world ticks. */
	void EnsurePrePhysicsOrderedAfterInput();

	/** Server: hand a remote player's applied input to Verse input, whose events the input RPC does not signal while Cadence replicates the input. */
	void ApplyServerInputToVerse(APlayerController& SourcePC, const UInputAction* Action, ETriggerEvent TriggerEvent, const FCadenceInputEntry& Entry, uint64 ServerFrame);

	/** The cache this provider is registered with. */
	TWeakObjectPtr<UCadenceStateCacheSubsystem> RegisteredWith;

	/** The PrePhysics phase tick handed to Cadence's ordering, and the subsystem it was handed to. */
	FTickFunction* OrderedPrePhysicsTick = nullptr;
	TWeakObjectPtr<UCadenceSubsystem> OrderedWith;

	TWeakObjectPtr<UCadenceInputSubsystem> InputSubsystem;
	FDelegateHandle ServerInputAppliedHandle;
};
