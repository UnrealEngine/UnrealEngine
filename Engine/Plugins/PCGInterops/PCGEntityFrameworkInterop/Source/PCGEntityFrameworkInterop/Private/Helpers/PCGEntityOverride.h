// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/ArrayView.h"
#include "Misc/NotNull.h"
#include "Templates/NonNullPointer.h"

#if WITH_EDITOR

namespace verse
{
	class entity;
}

namespace PCGEntityHelpers
{
	/**
	 * Announces the addition of entities to an entity's owned-entities array. Adding children in one batch skips the
	 * per-add notification that instanced-object overrides rely on, so the property change events have to be raised by
	 * hand once the batch is applied. Call this immediately after the batched add.
	 *
	 * Each added element is announced individually as an array add, which records it as a single override delta.
	 * Announcing the array as a whole instead would mark it replaced, and a replaced array of instanced subobjects
	 * forces the override manager to walk and override every property of every descendant entity.
	 */
	void SendOwnedEntitiesAddedEvent(TNotNull<verse::entity*> Entity, TConstArrayView<TNonNullPtr<verse::entity>> AddedEntities);
}

#endif // WITH_EDITOR
