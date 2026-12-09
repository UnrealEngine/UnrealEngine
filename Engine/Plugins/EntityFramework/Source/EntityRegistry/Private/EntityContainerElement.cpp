// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EntityContainerElement.h"
#include "Entity.h"
#include "EntityQueryIterator.h"
#include "EntityRegistryLogging.h"
#include "Misc/DateTime.h"

FEntityContainerElement::~FEntityContainerElement() = default;

void FEntityContainerElement::AddEntity(TNotNull<verse::entity*> Entity)
{
	// Only a transition into the element changes what iterators would produce, so repeat registrations
	// leave existing iterators valid.
	if (++Entities.FindOrAdd(Entity, 0) == 1)
	{
		UpdateWatermark();
	}
}

void FEntityContainerElement::RemoveEntity(TNotNull<verse::entity*> Entity)
{
	int32* ReferenceCount = Entities.Find(Entity);
	if (ReferenceCount == nullptr)
	{
		// Reachable when a component is unregistered from a container that never registered it, for
		// instance when its entity was reparented across a registry boundary between the two calls.
		ENTITYREGISTRY_LOGF(Verbose, "Entity %ls was not registered in this element, nothing to remove.", *Entity->GetName());
		return;
	}

	if (--(*ReferenceCount) <= 0)
	{
		UpdateWatermark();

		Entities.Remove(Entity);
	}
}

bool FEntityContainerElement::IsEmpty() const
{
	return Entities.IsEmpty();
}

void FEntityContainerElement::InitializeIterator(verse::entity_query_iterator& It) const
{
	It.Source = this;
	It.Watermark = CurrentWatermark;
}

bool FEntityContainerElement::IsIteratorValid(const verse::entity_query_iterator& It) const
{
	// TODO: This invalidation can change depending on the internal data structure in the FEntityContainerElement
	// E.g If we have a data structure that does not produce invalid iterators when adding elements etc. this
	// calculation can be relaxed.

	if (It.Watermark.TickStamp < CurrentWatermark.TickStamp)
	{
		return false;
	}

	if (It.Watermark.ChangeCount < CurrentWatermark.ChangeCount)
	{
		return false;
	}

	return true;
}

FEntityContainerElementEntities::TConstIterator FEntityContainerElement::CreateIterator() const
{
	return Entities.CreateConstIterator();
}

TArray<TNonNullPtr<verse::entity>> FEntityContainerElement::GetEntitiesCopy() const
{
	TArray<TNonNullPtr<verse::entity>> EntitiesCopy;
	Entities.GenerateKeyArray(EntitiesCopy);
	return EntitiesCopy;
}

void FEntityContainerElement::UpdateWatermark()
{
	CurrentWatermark.TickStamp = FDateTime::Now().GetTicks();
	++CurrentWatermark.ChangeCount;
}
