// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Set.h"
#include "Templates/NonNullPointer.h" // IWYU pragma: keep

class FEntityContainerElement;

namespace verse { class entity; }
namespace verse { class entity_query_iterator; }

struct FEntityContainerElementWatermark
{
private:
	friend FEntityContainerElement;

	int64 TickStamp = 0;
	int64 ChangeCount = 0;
};

using FEntityContainerElementEntities = TSet<TNonNullPtr<verse::entity>>;

class FEntityContainerElement
{
public:
	~FEntityContainerElement();

	void AddEntity(TNotNull<verse::entity*> Entity);
	void RemoveEntity(TNotNull<verse::entity*> Entity);

	bool IsEmpty() const;

	void InitializeIterator(verse::entity_query_iterator& It) const;
	bool IsIteratorValid(const verse::entity_query_iterator& It) const;

	FEntityContainerElementEntities::TConstIterator CreateIterator() const;
	TArray<TNonNullPtr<verse::entity>> GetEntitiesCopy() const;

private:
	void UpdateWatermark();
	FEntityContainerElementWatermark CurrentWatermark;
	FEntityContainerElementEntities Entities;
};
