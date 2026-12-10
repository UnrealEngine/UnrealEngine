// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*
 * The inheritance chain the node readers build from a node of a resolved entity tree for one call, and what the levels of a node removed.
 */

#pragma once

#include "Compose/EntityMetaDataInheritanceChain.h"
#include "Read/EntityMetaDataResolvePrivate.h"
#include "Read/EntityMetaDataResolvedEntityTree.h"

namespace UE::EntityMetaData::Read::Private
{

/**
 * The node's inheritance chain (what compose folds for each entity), made for one call.
 *
 * Results:
 *   - OutChain;
 *   - false for an invalid handle, and for a node whose nearest stored node is bound to a record that reads invalid (between a store
 *     change and the tree's next flush).
 *
 * Called on the game thread, by a caller that holds the metadata in use (FMetaDataUseScope) while it reads the chain.
 *
 * Steps, from the node's nearest stored node (the node itself, or an ancestor) down to the node:
 *   - the record's chain (Compose::Private::MakeInheritanceChain);
 *   - then each template-only node's, from its parent's: its parent's chain, one name deeper in every level path, plus its own prefab when
 *     the node is an instance root (GetOwnPrefabClass, whose class metadata is asked again on each call: UEntityClassMetaData::FindOrLoad),
 *     with its parent's issues (Compose::Private::FPrefabInheritanceChain::ParentEntityIssues);
 *   - this is the rule GetResolvedChildren lists children with.
 *
 * The chain's store (Compose::Private::FPrefabInheritanceChain::Store) is the tree's store (FResolvedEntityTree::GetStore).
 */
bool MakeNodeChain(const FResolvedEntityTree& InTree, FResolvedEntityId InNode, Compose::Private::FPrefabInheritanceChain& OutChain);

/** GetComposedRemovedSubObjects for a node of a resolved entity tree; nothing when the node's chain cannot be made (MakeNodeChain). */
void GetComposedRemovedSubObjects(const FResolvedEntityTree& InTree, FResolvedEntityId InNode, FComposedRemovedSubObjects& OutRemoved);

/**
 * The class of an entity, whatever its issues say: its record's (the store's class path of the entity), or for a template-only entity the
 * class of its template entity at its nearest prefab level. Empty when no level has the entity. For tools that also show an entity loading
 * does not create (a levels report); a consumer reads GetEntityClass, which has a status.
 */
FTopLevelAssetPath GetEntityClassPath(const Compose::Private::FPrefabInheritanceChain& InEntityChain, UEntityClassMetaData* InClassMetaData);

/** GetEntityClass (EntityMetaDataNodeReaders.h) of an entity's inheritance chain. */
FReadResult GetEntityClass(const Compose::Private::FPrefabInheritanceChain& InEntityChain, UEntityClassMetaData* InClassMetaData, FTopLevelAssetPath& OutClass);

} // namespace UE::EntityMetaData::Read::Private
