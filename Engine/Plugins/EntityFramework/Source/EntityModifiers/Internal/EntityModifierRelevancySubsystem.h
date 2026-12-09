// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Engine/World.h"
#include "Subsystems/WorldSubsystem.h"
#include "EntityModifierRelevancySubsystem.generated.h"

#define UE_API ENTITYMODIFIERS_API

class IEntityModifierRelevancyTarget;

// Per-world queue of relevancy targets whose structure has been invalidated and needs reconciling.
//
// Invalidation is an event rather than a polled state: a target enqueues itself once via
// IEntityModifierRelevancyTarget::InvalidateStructure(), and the queue is drained once per frame. Draining costs
// O(number of targets invalidated since the last frame), so a world in which nothing changed costs nothing - there is
// no per-modifier or per-stack work to pay for at scale.
//
// The drain runs on FWorldDelegates::OnWorldPreActorTick, i.e. before actors tick and before the tick groups run. That
// matters because reconciling registers UAF systems and their tick functions, which need to be in place before anything
// that would tick them this frame.
UCLASS(MinimalAPI)
class UEntityModifierRelevancySubsystem : public UWorldSubsystem
{
	GENERATED_BODY()

public:
	// Enqueue a target for reconciliation. Safe to call repeatedly; the target is only reconciled once per drain.
	UE_API void MarkPendingReconcile(TNotNull<IEntityModifierRelevancyTarget*> InTarget);

private:
	// USubsystem interface
	UE_API virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	UE_API virtual void Deinitialize() override;
	UE_API virtual bool DoesSupportWorldType(const EWorldType::Type WorldType) const override;

	// Reconcile every queued target and empty the queue. Targets invalidated during the drain are picked up by the next
	// frame's drain rather than extending this one, which bounds the work done per frame and avoids re-entrancy.
	void DrainPendingReconciles();

	// Bound to FWorldDelegates::OnWorldPreActorTick; drains only when the tick is for our own world.
	void OnWorldPreActorTick(UWorld* InWorld, ELevelTick InTickType, float InDeltaSeconds);

	// Targets awaiting reconciliation. Held weakly so a stack torn down between invalidation and drain simply drops out
	// of the queue. Only ever holds targets invalidated since the last drain, so it stays short.
	TArray<TWeakObjectPtr<UObject>> PendingTargets;

	FDelegateHandle PreActorTickHandle;
};

#undef UE_API
