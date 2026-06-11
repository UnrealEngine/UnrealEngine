// Copyright Epic Games, Inc. All Rights Reserved.

#include "EntityContainerElement.h"
#include "Entity.h" // IWYU pragma: keep
#include "EntityQueryIterator.h"
#include "Misc/DateTime.h"

FEntityContainerElement::~FEntityContainerElement() = default;

void FEntityContainerElement::AddEntity(TNotNull<verse::entity*> Entity)
{
	Entities.Add(Entity);

	UpdateWatermark();
}

void FEntityContainerElement::RemoveEntity(TNotNull<verse::entity*> Entity)
{
	UpdateWatermark();
	
	Entities.Remove(Entity);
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
	return FEntityContainerElementEntities::TConstIterator(Entities);
}

TArray<TNonNullPtr<verse::entity>> FEntityContainerElement::GetEntitiesCopy() const
{
	return Entities.Array();
}

void FEntityContainerElement::UpdateWatermark()
{
	CurrentWatermark.TickStamp = FDateTime::Now().GetTicks();
	++CurrentWatermark.ChangeCount;
}
