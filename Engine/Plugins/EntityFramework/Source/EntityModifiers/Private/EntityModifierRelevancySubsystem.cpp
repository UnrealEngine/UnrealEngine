// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EntityModifierRelevancySubsystem.h"

#include "IEntityModifierRelevancyTarget.h"

void UEntityModifierRelevancySubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);

	PreActorTickHandle = FWorldDelegates::OnWorldPreActorTick.AddUObject(this, &UEntityModifierRelevancySubsystem::OnWorldPreActorTick);
}

void UEntityModifierRelevancySubsystem::Deinitialize()
{
	FWorldDelegates::OnWorldPreActorTick.Remove(PreActorTickHandle);
	PreActorTickHandle.Reset();

	PendingTargets.Reset();

	Super::Deinitialize();
}

void UEntityModifierRelevancySubsystem::OnWorldPreActorTick(UWorld* InWorld, ELevelTick InTickType, float InDeltaSeconds)
{
	// OnWorldPreActorTick is a global delegate, so filter to the world we belong to. Note we deliberately do not filter
	// on InTickType: editor worlds tick as LEVELTICK_ViewportsOnly and still need their stacks reconciled so that the
	// editor preview animates.
	if (InWorld == GetWorld())
	{
		DrainPendingReconciles();
	}
}

void UEntityModifierRelevancySubsystem::MarkPendingReconcile(TNotNull<IEntityModifierRelevancyTarget*> InTarget)
{
	if (UObject* TargetObject = Cast<UObject>(InTarget))
	{
		// The queue only ever holds targets invalidated since the last drain, so it stays short enough that a linear
		// unique-add is cheaper than maintaining a set alongside it.
		PendingTargets.AddUnique(TargetObject);
	}
}

void UEntityModifierRelevancySubsystem::DrainPendingReconciles()
{
	if (PendingTargets.IsEmpty())
	{
		return;
	}

	// Take the queue before reconciling: a reconcile can invalidate further targets (a modifier completing its creation
	// inside the pass re-invalidates the stack it belongs to), and those belong to the next frame's drain.
	TArray<TWeakObjectPtr<UObject>> TargetsToReconcile = MoveTemp(PendingTargets);
	PendingTargets.Reset();

	for (const TWeakObjectPtr<UObject>& WeakTarget : TargetsToReconcile)
	{
		constexpr bool bEvenIfGarbage = true;	// Get even if marked as garbage by replication, as we still need to unhook dependencies
		if (IEntityModifierRelevancyTarget* Target = Cast<IEntityModifierRelevancyTarget>(WeakTarget.Get(bEvenIfGarbage)))
		{
			Target->ReconcilePendingStructure();
		}
	}
}

bool UEntityModifierRelevancySubsystem::DoesSupportWorldType(const EWorldType::Type WorldType) const
{
	return Super::DoesSupportWorldType(WorldType) || WorldType == EWorldType::EditorPreview;
}