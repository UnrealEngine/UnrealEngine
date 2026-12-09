// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Map.h"
#include "Templates/NonNullPointer.h"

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

/**
 * An entity is registered here once per component whose class chain includes this element's type, so the
 * same entity is counted several times for shared base types (every component contributes to the
 * verse::component bucket). The count is what makes removal safe: dropping one component must not evict an
 * entity that its other live components still keep in this bucket.
 */
using FEntityContainerElementEntities = TMap<TNonNullPtr<verse::entity>, int32>;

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
