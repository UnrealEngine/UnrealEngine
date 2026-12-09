// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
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

	/**
	 * Adds to ParentEntity the entities that were constructed directly under it, and returns the ones it accepted.
	 * Constructing an entity under its parent skips the rename that normally gives it a package, so each entity gets
	 * its package here when the parent saves its owned entities externally: adding a child whose packaging disagrees
	 * with its parent's asserts.
	 */
	TArray<TNonNullPtr<verse::entity>> AddConstructedEntities(TNotNull<verse::entity*> ParentEntity, TConstArrayView<TNonNullPtr<verse::entity>> Entities);
}

#endif // WITH_EDITOR
