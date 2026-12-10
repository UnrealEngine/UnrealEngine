// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*
 * The internals of FResolvedEntityTree that other files share: the prefab class rule the tree shares with the walk it is checked against, and
 * the check of each flush against that walk.
 */

#pragma once

#include "Read/EntityMetaDataReadersPrivate.h"
#include "Read/EntityMetaDataResolvePrivate.h"
#include "Read/EntityMetaDataResolvedEntityTree.h"

namespace UE::EntityMetaData::Read::Private
{

/**
 * The class of the prefab whose instance the entity is (the entity is an instance root: its own class has class metadata), or an empty path.
 * A resolve rule, shared by the tree and the walk it is checked against (CompareTreeWithWalk).
 */
FTopLevelAssetPath GetOwnPrefabClassPath(const Compose::Private::FPrefabInheritanceChain& InEntityChain);

/** Whether each flush is checked: while an automation test runs, or with SceneGraph.EntityMetaData.ResolvedTree.VerifyAfterFlush on. */
bool IsVerifyResolvedTreeAfterFlushEnabled();

/** When IsVerifyResolvedTreeAfterFlushEnabled: compares the tree with a recomputed walk and logs an error per difference. */
void VerifyAfterUpdate(FResolvedEntityTree& InOutTree);

/** What the module's other files read of an FResolvedEntityTree that no consumer of the tree does. */
struct FResolvedEntityTreeInternalAccess
{
	static bool IsRecursivePrefabInstance(const FResolvedEntityTree& InTree, FResolvedEntityId InNode)
	{
		return InTree.IsRecursivePrefabInstance(InNode);
	}
};

} // namespace UE::EntityMetaData::Read::Private
