// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*
 * Test support of the resolved entity tree: the tests' access to its private state, and the comparison of the tree with the recomputed walk of
 * a store's resolved tree, the oracle the tree is compared with after each update (Read::Private::CompareTreeWithWalk).
 */

#pragma once

#if WITH_DEV_AUTOMATION_TESTS

#include "Read/EntityMetaDataResolvedEntityTree.h"

namespace UE::EntityMetaData::Read
{

/**
 * The tests' access to what a resolved entity tree holds that no consumer reads (FResolvedEntityTree declares it friend). The functions that
 * read the tree's private state are defined with the tree.
 */
struct FResolvedEntityTreeTestAccess
{
	/** Whether anything listens to the tree's OnChanged or OnRebuilt (FResolvedEntityTree::HasListeners). */
	static bool HasListeners(const FResolvedEntityTree& InTree)
	{
		return InTree.HasListeners();
	}

	/** 0 for a root; INDEX_NONE for an invalid handle. */
	static int32 GetDepth(const FResolvedEntityTree& InTree, FResolvedEntityId InNode)
	{
		if (!InTree.IsValid(InNode))
		{
			return INDEX_NONE;
		}
		int32 Depth = 0;
		for (FResolvedEntityId Parent = InTree.GetParent(InNode); Parent.IsSet(); Parent = InTree.GetParent(Parent))
		{
			++Depth;
		}
		return Depth;
	}

	/**
	 * Whether the node is a template-only instance of a prefab whose template is already being resolved on the node's path (a prefab that holds
	 * an instance of itself): such a node has no children (FResolvedEntityTree::IsRecursivePrefabInstance).
	 */
	static bool IsRecursivePrefabInstance(const FResolvedEntityTree& InTree, FResolvedEntityId InNode)
	{
		return InTree.IsRecursivePrefabInstance(InNode);
	}

	/**
	 * The nodes the last flush that applied changes bound to another record or another own prefab class, each once, in the order they were
	 * rebound; those still valid. A flush with nothing pending leaves the list as it was. Empty after Build and after a flush that rebound
	 * every node (a store rebuilt). Each of them also has an updated entry.
	 */
	static TArray<FResolvedEntityId> GetReboundInLastFlush(const FResolvedEntityTree& InTree);

	/** Whether the pending batch holds the node's path, read when the store announced its record as reparenting or removing. */
	static bool HasCapturedPath(const FResolvedEntityTree& InTree, FResolvedEntityId InNode);

	/** Whether the pending batch holds the node's state (transform, class, issues), read when the store first announced its record as updating. */
	static bool HasCapturedState(const FResolvedEntityTree& InTree, FResolvedEntityId InNode);

	/** How many captures the pending batch holds: paths and states together. 0 right after a flush. */
	static int32 NumCaptured(const FResolvedEntityTree& InTree);

	/** How many values of the provider InTree computed since its cache was made: a cached value read again does not count. */
	template <typename TProvider>
	static int32 GetNumComputed(const FResolvedEntityTree& InTree)
	{
		const Private::FResolvedEntityProviderCache* Cache = InTree.FindProviderCache(Private::GetProviderIndex<TProvider>());
		return Cache != nullptr ? Cache->NumComputed : 0;
	}

	/** How many slots of InTree's cache of the provider hold a value, of a valid node or not; 0 without a cache. */
	template <typename TProvider>
	static int32 GetNumValues(const FResolvedEntityTree& InTree)
	{
		const Private::FResolvedEntityProviderCache* Cache = InTree.FindProviderCache(Private::GetProviderIndex<TProvider>());
		return Cache != nullptr ? Cache->NumValues() : 0;
	}

	/** Whether the provider has a cache in InTree: none until the provider's first Get. */
	template <typename TProvider>
	static bool HasProviderCache(const FResolvedEntityTree& InTree)
	{
		return InTree.FindProviderCache(Private::GetProviderIndex<TProvider>()) != nullptr;
	}
};

} // namespace UE::EntityMetaData::Read

namespace UE::EntityMetaData::Read::Private
{

/**
 * Compares the tree with a recomputed walk of its store's resolved tree (the walk of the tests, EntityMetaDataResolvedTreeWalk.h): per entity,
 * its place (parent, name, depth), its binding (record id), its own prefab class, whether it is a recursive prefab instance, its path (and the lookup of the node by that
 * path), its inheritance chain (MakeNodeChain against the walk's), its issues and its world transform with its read result (the walk's
 * against FWorldTransformProvider); then the order of the roots and of each node's children, and the counters. One line per difference in
 * OutDifferences.
 */
void CompareTreeWithWalk(FResolvedEntityTree& InOutTree, TArray<FString>& OutDifferences);

} // namespace UE::EntityMetaData::Read::Private

#endif // WITH_DEV_AUTOMATION_TESTS
