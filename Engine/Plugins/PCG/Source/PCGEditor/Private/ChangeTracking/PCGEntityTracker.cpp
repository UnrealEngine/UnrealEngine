// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_EDITOR

#include "ChangeTracking/PCGEntityTracker.h"

#include "PCGTrackingManager.h"

#include "Entity.h"
#include "Component.h"
#include "SceneGraphUtil.h"

namespace PCGEntityTracker
{
	bool ShouldDelayEntity(const verse::entity* InEntity)
	{
		// Entity currently not added to scene...
		return !InEntity->IsInScene();
	}

	constexpr FLazyName Name("EntityTracker");
}

FPCGEntityTracker::FPCGEntityTracker(FPCGTrackingManager* InOwner)
	: IPCGChangeTracker(InOwner)
{
}

FPCGEntityTracker::~FPCGEntityTracker()
{
}

TUniquePtr<IPCGChangeTracker> FPCGEntityTracker::MakeInstance(FPCGTrackingManager* InOwner)
{
	return TUniquePtr<IPCGChangeTracker>(new FPCGEntityTracker(InOwner));
}

FName FPCGEntityTracker::GetName()
{
	return PCGEntityTracker::Name.Resolve();
}

void FPCGEntityTracker::Tick()
{
	auto LocalDelayedChangedEntities = MoveTemp(DelayedChangedEntities);
	DelayedChangedEntities.Empty();

	for (const auto& EntityToObject : LocalDelayedChangedEntities)
	{
		const verse::entity* Entity = EntityToObject.Key.ResolveObjectPtr();
		const UObject* Object = EntityToObject.Value.Get<0>().ResolveObjectPtr();
		const FPCGTrackingChangeID& ChangeID = EntityToObject.Value.Get<1>();

		if (!Entity)
		{
			continue;
		}

		OnEntityChanged(Entity, ChangeID, Object);
	}
}

bool FPCGEntityTracker::OnObjectPropertyChanged(const UObject* InObject, FPropertyChangedEvent& InEvent)
{
	check(Owner->IsTracking());
	
	bool bHandled = false;
	const verse::entity* Entity = Cast<verse::entity>(InObject);
	if (!Entity)
	{
		const verse::component* Component = Cast<verse::component>(InObject);
		if (Component)
		{
			Entity = Component->GetEntity();
			bHandled = true;
		}
	}
	else
	{
		bHandled = true;
	}

	if (Entity && InEvent.ChangeType != EPropertyChangeType::Interactive)
	{
		OnEntityChanged(Entity, PCGEntityTracker::EntityChanged, InObject);
	}
	return bHandled;
}

void FPCGEntityTracker::OnEntityChanged(const verse::entity* InEntity, const FPCGTrackingChangeID& InChangeID, const UObject* InOriginatingChangeObject)
{
	if (!InEntity)
	{
		return;
	}

	if (PCGEntityTracker::ShouldDelayEntity(InEntity))
	{
		if (!DelayedChangedEntities.Contains(InEntity))
		{
			DelayedChangedEntities.Emplace(InEntity, { InOriginatingChangeObject, InChangeID });
		}

		return;
	}

	FPCGSelectionKey SelectionKey = FPCGSelectionKey::CreateFromObjectPtr(InEntity);

	TArray<FBox> Bounds;
	FBoxSphereBounds EntityBounds;
	
	TNotNull<const verse::entity*> EntityPtr(InEntity);
	if (UE::SceneGraphUtil::GetEntityBounds(EntityPtr, EntityBounds, { .bIncludeOwnedEntities = false }))
	{
		Bounds.Add(EntityBounds.GetBox());
	}

	Owner->OnSelectionKeyChanged(SelectionKey, InOriginatingChangeObject, Bounds);
}

#endif // WITH_EDITOR