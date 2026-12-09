// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_EDITOR

#include "ChangeTracking/PCGEntityTracker.h"

#include "PCGContext.h"
#include "PCGTrackingManager.h"
#include "Helpers/PCGEntityChangeOrigin.h"

#include "Component.h"
#include "Editor.h"
#include "Entity.h"
#include "SceneGraphUtil.h"
#include "Misc/TransactionObjectEvent.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UnrealType.h"

FPCGEntityTracker::FPCGEntityTracker(FPCGTrackingManager* InOwner)
	: IPCGChangeTracker(InOwner)
{
	FCoreUObjectDelegates::OnObjectModified.AddRaw(this, &FPCGEntityTracker::OnObjectModified);
	FCoreUObjectDelegates::OnObjectTransacted.AddRaw(this, &FPCGEntityTracker::OnObjectTransacted);
}

FPCGEntityTracker::~FPCGEntityTracker()
{
	FCoreUObjectDelegates::OnObjectModified.RemoveAll(this);
	FCoreUObjectDelegates::OnObjectTransacted.RemoveAll(this);
}

TUniquePtr<IPCGChangeTracker> FPCGEntityTracker::MakeInstance(FPCGTrackingManager* InOwner)
{
	return TUniquePtr<IPCGChangeTracker>(new FPCGEntityTracker(InOwner));
}

FName FPCGEntityTracker::GetName()
{
	return FName("EntityTracker");
}

void FPCGEntityTracker::QueueObjectChange(const UObject* InObject)
{
	if (!Owner->IsTracking() || !InObject || InObject->IsTemplate())
	{
		return;
	}

	const verse::entity* Entity = Cast<verse::entity>(InObject);
	if (!Entity)
	{
		if (const verse::component* Component = Cast<verse::component>(InObject))
		{
			Entity = Component->GetEntity();
		}
	}

	if (!Entity || Entity->GetWorld() != Owner->GetWorld())
	{
		return;
	}

	const UObject* OriginatingObject = FPCGEntityChangeOriginScope::GetCurrentOrigin();
	if (!OriginatingObject)
	{
		OriginatingObject = InObject;
		if (const FPCGContext* Context = FPCGContext::GetContextForThread(); Context && Context->ExecutionSource.IsValid())
		{
			OriginatingObject = Context->ExecutionSource.GetWeakObjectPtr().Get();
		}
	}

	FPendingEntityChangeKey Key
	{
		.Entity = Entity,
		.OriginatingObject = OriginatingObject
	};

	if (!PendingChanges.Contains(Key))
	{
		PendingChanges.Add(MoveTemp(Key), FPendingEntityChangeValue{Entity->GetParentNative()});
	}
}

void FPCGEntityTracker::OnObjectModified(UObject* InObject)
{
	// Capture the parent before deletion or reparenting can detach the entity.
	QueueObjectChange(InObject);
}

void FPCGEntityTracker::OnObjectTransacted(UObject* InObject, const FTransactionObjectEvent& InEvent)
{
	if (InEvent.GetEventType() == ETransactionObjectEventType::UndoRedo)
	{
		QueueObjectChange(InObject);
	}
}

bool FPCGEntityTracker::OnObjectPropertyChanged(const UObject* InObject, FPropertyChangedEvent& InEvent)
{
	if (!InObject || (!InObject->IsA<verse::entity>() && !InObject->IsA<verse::component>()))
	{
		return false;
	}

	// Unattached entities and entities temporarily detached by PreEditChange have no world.
	// Consume their notifications so the generic fallback cannot refresh graphs without the PCG origin.
	QueueObjectChange(InObject);
	return true;
}

void FPCGEntityTracker::Tick()
{
	if (!Owner->IsTracking())
	{
		PendingChanges.Reset();
		return;
	}

	// Modify precedes property notifications, so retain the original parent through interactive transactions.
	if (GEditor && GEditor->IsTransactionActive())
	{
		return;
	}

	FPendingEntityChangeMap Changes = MoveTemp(PendingChanges);
	PendingChanges.Reset();

	for (const auto& [Key, Value] : Changes)
	{
		const verse::entity* Entity = Key.Entity.ResolveObjectPtr();
		if (!Entity || !Entity->IsInScene())
		{
			Entity = Value.Parent.ResolveObjectPtr();
		}

		if (!Entity || Entity->GetWorld() != Owner->GetWorld())
		{
			continue;
		}

		const UObject* OriginatingObject = Key.OriginatingObject.ResolveObjectPtr();
		if (!OriginatingObject)
		{
			OriginatingObject = Entity;
		}

		TArray<FBox> Bounds;
		FBoxSphereBounds EntityBounds;
		const TNotNull<const verse::entity*> EntityPtr(Entity);
		if (UE::SceneGraphUtil::GetEntityBounds(EntityPtr, EntityBounds, {.bIncludeOwnedEntities = false}))
		{
			Bounds.Add(EntityBounds.GetBox());
		}

		Owner->OnSelectionKeyChanged(FPCGSelectionKey::CreateFromObjectPtr(Entity), OriginatingObject, Bounds);
	}
}

#endif // WITH_EDITOR
