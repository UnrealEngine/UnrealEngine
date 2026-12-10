// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Delegates/Delegate.h"
#include "EntityMetaDataStore.h"
#include "Misc/GeneratedTypeName.h"
#include "Read/EntityMetaDataReaders.h"
#include "Templates/Function.h"
#include "Templates/UniquePtr.h"
#include "UObject/NameTypes.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/TopLevelAssetPath.h"
#include "UObject/WeakObjectPtrTemplates.h"

#define UE_API ENTITYMETADATA_API

class UEntityClassMetaData;

/**
 * The resolved entity tree of a store: every entity loading would create, the store's entities and the ones only a prefab's template
 * has.
 *
 * Results:
 *   - kept as nodes a consumer holds handles to across frames;
 *   - updated from the store's change sets instead of being walked again.
 *
 * The store alone is not enough, because it lists only the entities its packages saved.
 *   - A prefab instance's child that only the prefab's template has (added to the prefab after the placing map was saved) is not in the
 *     store and has no id.
 *   - A store entity's id changes whenever it moves between packages.
 *   - The tree gives every entity of the resolved tree a handle (FResolvedEntityId) that stays valid while the entity keeps its place and
 *     its name, and tells its listeners which nodes were added, removed or changed, at most once per flush. That is usually once per frame,
 *     but a consumer may get several change sets in one frame: a store change made during a flush is flushed again in the same tick, and
 *     FlushPendingChanges also runs on demand.
 *
 * Handles across a store rebuild (a Refresh): every node is bound again by path, and the handles of the entities still there are kept. A map
 * loaded in the editor is a new world, with a new tree: no handle of the old tree carries over (UEntityWorldMetaDataResolvedTree).
 *   - with no listener of any of its events, the nodes are bound again at once, in OnStoreRebuilt, so that a read right after the rebuild
 *     gets the rebuilt store;
 *   - with a listener, the nodes are bound again at the next flush, which broadcasts OnRebuilt. A consumer that keeps handles listens:
 *     OnRebuilt is the only signal that every value may have changed.
 *
 * Example: a prefab P_Truck whose template has a child entity Trailer, and a map M that places Truck_1, an instance of P_Truck, saved before
 * P_Truck's template gained Trailer:
 *   - map M's store holds Truck_1 and not Truck_1.Trailer;
 *   - the tree has a node for each: Truck_1's is bound to Truck_1's store entity, Trailer's is template-only;
 *   - when map M is saved again with Truck_1 moved to a package of its own, Truck_1's store entity id changes, and Truck_1's node keeps its
 *     handle (it is bound to the new store entity).
 */
namespace UE::EntityMetaData::Read
{

class FResolvedEntityTree;
struct FResolvedEntityTreeUpdate;

/**
 * Handle to a node of an FResolvedEntityTree: an entity of the resolved tree, stored or template-only. A value or parameter named Node is a
 * handle to the node.
 *
 * Results:
 *   - valid while the node's key (its parent node and its leaf name; a root has no parent) is in the tree;
 *   - invalid once the node is deleted.
 *
 * A handle is valid only for the tree that gave it. The serials come from one process-wide counter, so a handle kept from a closed world's
 * tree does not name a node of another tree, unless that counter wrapped meanwhile (after about four billion nodes created in the process).
 */
struct FResolvedEntityId
{
	int32 Index = INDEX_NONE;
	uint32 Serial = 0;

	/**
	 * Whether the handle names a node slot at all: false only for a default-constructed handle. It does not say that the node still exists:
	 * bool FResolvedEntityTree::IsValid(FResolvedEntityId InNode) const, asked of the tree that gave the handle, does.
	 */
	bool IsSet() const
	{
		return Index != INDEX_NONE;
	}

	bool operator==(const FResolvedEntityId& Other) const = default;

	friend uint32 GetTypeHash(const FResolvedEntityId& InNode)
	{
		return HashCombineFast(::GetTypeHash(InNode.Index), ::GetTypeHash(InNode.Serial));
	}
};

/**
 * A node whose values may have changed in a batch (FResolvedEntityTreeChanges::Updated).
 *
 * Example: a map M places an entity Truck_1 with a child entity Cab.
 *   - Map M is saved with Truck_1's mesh changed: {Truck_1, false} (only Truck_1's own values changed).
 *   - Saved with Truck_1 moved instead: {Truck_1, true} (Cab's world transform changed too, without a change of its own).
 */
struct FResolvedEntityUpdated
{
	/** The node; valid. */
	FResolvedEntityId Id;

	/** True: the values of every node of Id's subtree may have changed too (FResolvedEntityTree::ForEachInSubtree). False: only Id's. */
	bool bSubtree = false;
};

/** A node a batch deleted (FResolvedEntityTreeChanges::Removed). */
struct FResolvedEntityRemoved
{
	/** The node; invalid. */
	FResolvedEntityId Id;

	/** The resolved path the node had (FResolvedEntityTree::GetPath). */
	FSoftObjectPath Path;
};

/**
 * What one flush of an FResolvedEntityTree changed (FResolvedEntityTree::OnChanged, OnRebuilt).
 *
 * Nodes only. A store can hold an entity that loading does not create, and the tree has no node for such an entity:
 *   - its class is missing (EIssue::ClassMissing);
 *   - it was saved as a child of a prefab instance and the prefab's template no longer has that child (EIssue::TemplateChildMissing);
 *   - a prefab level removed it, or it is saved under an entity of one of these kinds.
 * A store change that reaches only such entities changes no node: the flush has nothing to report and OnChanged is not broadcast. A consumer
 * that shows these entities next to the nodes (the metadata viewer's "Show entities loading does not create") follows the store itself
 * (UEntityWorldMetaData::OnStoreChanged).
 */
struct FResolvedEntityTreeChanges
{
	/** The nodes created, parents before children; valid. */
	TArray<FResolvedEntityId> Added;

	/** The nodes deleted, children before parents. */
	TArray<FResolvedEntityRemoved> Removed;

	/**
	 * The nodes whose values may have changed, created nodes excluded (they are in Added). No entry lies in the subtree of a bSubtree entry.
	 * Read each entry's subtree with FResolvedEntityTree::ForEachInSubtree when bSubtree is set.
	 *
	 * A node whose binding changed (it gained a store entity, lost one, is bound to a new store entity id for the same path, or its own prefab
	 * class changed, GetOwnPrefabClass) is reached with its subtree: listed with bSubtree, or inside the subtree of an ancestor's bSubtree entry.
	 */
	TArray<FResolvedEntityUpdated> Updated;

	/** OnRebuilt only: every node that is not in Added may have changed. */
	bool bAllUpdated = false;

	/** Whether the batch changed nothing. Never for an OnRebuilt batch (bAllUpdated), even one with no node: every node may have changed. */
	bool IsEmpty() const
	{
		return !bAllUpdated && Added.IsEmpty() && Removed.IsEmpty() && Updated.IsEmpty();
	}
};

/** When a provider's cached value of a node is dropped at a flush. */
enum class EResolvedEntityInvalidation : uint8
{
	/** Dropped when the node has an updated entry: alone, or inside the subtree of a bSubtree entry. */
	Node,

	/** Dropped on the updated node's whole subtree, even for an entry that is not bSubtree: the value folds the node's ancestors. */
	NodeAndSubtree,
};

/**
 * A value a provider derived for a node, with how far it can be relied on: the read result of the readers the provider used (status, issues,
 * stale and unavailable fields), cached with the value.
 */
template <typename T>
struct TResolvedEntityValue : FReadResult
{
	/** Set when HasOutput. */
	T Value = T();
};

/** A registered provider, as FResolvedEntityTree::ForEachRegisteredProvider lists it. */
struct FResolvedEntityProviderInfo
{
	/**
	 * The provider's name: "WorldTransform". Unique in the process: the providers are found by name (FindOrRegisterProvider), and a provider of
	 * another type registered under a name already taken is refused.
	 */
	FName Name;

	EResolvedEntityInvalidation Invalidation = EResolvedEntityInvalidation::Node;

	/** The node's value as text, computed when it is not cached: "<status> (<issues>) <value>". For dumps and tests. */
	TFunction<FString(FResolvedEntityTree& InOutTree, FResolvedEntityId InNode)> Describe;
};

namespace Private
{

/** The module's own access to what FResolvedEntityTree keeps private (EntityMetaDataResolvedEntityTreePrivate.h). */
struct FResolvedEntityTreeInternalAccess;

/** The slot of a node in its tree (FResolvedEntityId::Index): reused by the next node created once the node is deleted. */
using FNodeSlot = int32;

/** The cache of one provider in one tree, type-erased (TResolvedEntityProviderCache). Sized and dropped by the tree only. */
class FResolvedEntityProviderCache
{
public:
	virtual ~FResolvedEntityProviderCache() = default;

	/**
	 * Makes room for a value per node slot. Called by the tree when the cache is made and at the end of each flush, never while values are
	 * handed out: a value never moves before the tree's next update.
	 */
	virtual void SetNumNodeSlots(int32 InNumNodeSlots) = 0;

	/** Drops the value of the node in slot InNodeSlot, with what the value holds. */
	virtual void Drop(FNodeSlot InNodeSlot) = 0;

	/** Drops every value. */
	virtual void Reset() = 0;

	virtual SIZE_T GetAllocatedSize() const = 0;

	/** How many slots hold a value, whether or not their node still exists; tests read it to check that a deleted node's value is dropped. */
	virtual int32 NumValues() const = 0;

	/**
	 * How many values were computed since the cache was made (Reset keeps the count); tests read it to check that a cached value is not
	 * computed again.
	 */
	int32 NumComputed = 0;
};

/**
 * The cache of one provider: one entry per node slot, the node's serial checked on every read so a deleted or reused slot reads as missing.
 * Dense: the world transform is asked for every node by the consumers that ask for it at all. The tree sizes it (SetNumNodeSlots) before
 * any value is handed out, so that a Compute reading other nodes of the same provider (a parent's world transform) never moves the values.
 */
template <typename T>
class TResolvedEntityProviderCache final : public FResolvedEntityProviderCache
{
public:
	/** The node's cached value, or null: never computed, dropped, or the slot holds another node now (another serial). */
	const TResolvedEntityValue<T>* Find(FResolvedEntityId InNode) const
	{
		const FEntry* Entry = Entries.IsValidIndex(InNode.Index) ? &Entries[InNode.Index] : nullptr;
		return Entry != nullptr && Entry->NodeSerial == InNode.Serial ? &Entry->Value : nullptr;
	}

	/** Keeps InValue as the node's value. The reference is valid until the tree's next update. */
	const TResolvedEntityValue<T>& Add(FResolvedEntityId InNode, TResolvedEntityValue<T>&& InValue)
	{
		check(Entries.IsValidIndex(InNode.Index));
		FEntry& Entry = Entries[InNode.Index];
		Entry.NodeSerial = InNode.Serial;
		Entry.Value = MoveTemp(InValue);
		++NumComputed;
		return Entry.Value;
	}

	virtual void SetNumNodeSlots(int32 InNumNodeSlots) override
	{
		if (Entries.Num() < InNumNodeSlots)
		{
			Entries.SetNum(InNumNodeSlots);
		}
	}

	virtual void Drop(FNodeSlot InNodeSlot) override
	{
		if (Entries.IsValidIndex(InNodeSlot))
		{
			Entries[InNodeSlot] = FEntry();
		}
	}

	virtual void Reset() override
	{
		Entries.Reset();
	}

	virtual SIZE_T GetAllocatedSize() const override
	{
		return Entries.GetAllocatedSize();
	}

	virtual int32 NumValues() const override
	{
		int32 Num = 0;
		for (const FEntry& Entry : Entries)
		{
			Num += Entry.NodeSerial != 0 ? 1 : 0;
		}
		return Num;
	}

private:
	struct FEntry
	{
		/** The serial of the node the value is of; 0 when there is none. */
		uint32 NodeSerial = 0;
		TResolvedEntityValue<T> Value;
	};

	TArray<FEntry> Entries;
};

/** "<status> (<issues>) <value>" of the node's value of the provider; computes the value when it is not cached. */
template <typename TProvider>
FString DescribeProviderValue(FResolvedEntityTree& InOutTree, FResolvedEntityId InNode);

/**
 * The process-wide index of the provider named InInfo.Name, registering it on the first call for that name.
 *
 * Results:
 *   - looked up by name in the EntityMetaData module: every module that asks for a provider gets the same index, and the same cache in each
 *     tree;
 *   - INDEX_NONE, with an ensure, for a registration under a name taken by another type;
 *   - INDEX_NONE, with an ensure, for a type declared in an anonymous namespace.
 *
 * Refused because the two would share one cache, each reading it as its own value type. InTypeName is the provider type's name
 * (GetGeneratedTypeName), the same in every module of the process.
 *
 * A provider is never unregistered: the registry keeps its functions for the life of the process. Every provider is registered from the
 * EntityMetaData module, which holds the registry too, so they are unloaded together; a provider registered from a module that can be
 * unloaded on its own would need an unregistration.
 */
UE_API int32 FindOrRegisterProvider(FResolvedEntityProviderInfo InInfo, const TCHAR* InTypeName, TFunction<TUniquePtr<FResolvedEntityProviderCache>()> InMakeCache);

/**
 * The provider's index (FindOrRegisterProvider), kept after the first call in each module that asks. INDEX_NONE when the registration was
 * refused (the name is another provider type's): the tree then reads the provider as Unavailable and keeps no cache of it.
 */
template <typename TProvider>
int32 GetProviderIndex()
{
	static const int32 Index = FindOrRegisterProvider(FResolvedEntityProviderInfo{ TProvider::GetName(), TProvider::Invalidation, [](FResolvedEntityTree& InOutTree, FResolvedEntityId InNode)
	{
		return DescribeProviderValue<TProvider>(InOutTree, InNode);
	} }, GetGeneratedTypeName<TProvider>(), []() -> TUniquePtr<FResolvedEntityProviderCache>
	{
		return MakeUnique<TResolvedEntityProviderCache<typename TProvider::FValue>>();
	});
	return Index;
}

} // namespace Private

/**
 * The resolved tree of a store (Read::GetResolvedChildren from each of the store's roots) as persistent nodes.
 *
 * Results:
 *   - structure is stored; values are read through the store's composed records and the prefab template stores (the node readers,
 *     EntityMetaDataNodeReaders.h), or derived and cached on demand by providers (Get);
 *   - a node's key is its parent node and its leaf name (the name with its number, so its unique suffix), as loading names an entity within
 *     its outer; a root's key is its leaf name, with no parent. The store entity a node is bound to is not part of its key (the example at
 *     the top of this file).
 *
 * The tree is used on the game thread only, and changes as follows:
 *   - built lazily (Build): until then store events are ignored;
 *   - updated at each flush from the store's change sets: only where the change sets say something changed, plus the template-only
 *     subtrees under those places;
 *   - the owner (UEntityWorldMetaDataResolvedTree for an editor world, a test for a hand-made store) calls OnStoreChanging, OnStoreChanged
 *     and OnStoreRebuilt from the store's events (FResolvedEntityTreeOwnerAccess), then FlushPendingChanges once per frame.
 *
 * Between a store change and the flush the tree shows the last consistent structure:
 *   - a node may be bound to a store entity id that reads invalid (its readers answer Unavailable);
 *   - a new store entity has no node yet.
 *
 * For a consumer of the tree (a tool listing entities, a proxy drawing them):
 *   - a first full build walks ForEachDepthFirst (every node, parents before children, with its depth); rows filled when they are expanded
 *     ask ForEachChild. Neither sorts: a consumer that shows children sorts them;
 *   - it listens to OnChanged and OnRebuilt, or keeps no handle: a kept handle reads invalid once its node is deleted, which only the
 *     Removed list of these two events tells, and OnRebuilt is the only signal of a Refresh (every value may have changed);
 *   - a rename or a reparent is a removal plus an addition: the node is deleted with its subtree, and a new node, with a new handle, is
 *     created at the new key. Nothing links the two;
 *   - it reads a store entity id (GetStoreEntityId) when it needs one and keeps none across frames: the id changes when the entity moves
 *     between packages, and at every Refresh.
 */
class FResolvedEntityTree
{
public:
	DECLARE_MULTICAST_DELEGATE_TwoParams(FOnChanged, const FResolvedEntityTree&, const FResolvedEntityTreeChanges&);
	DECLARE_MULTICAST_DELEGATE_TwoParams(FOnRebuilt, const FResolvedEntityTree&, const FResolvedEntityTreeChanges&);

	/** A tree of InStore's entities. InClassMetaData null: no prefab level is read, so every node is a stored node. */
	UE_API FResolvedEntityTree(const FEntityMetaDataStore& InStore, UEntityClassMetaData* InClassMetaData);
	UE_API ~FResolvedEntityTree();
	UE_NONCOPYABLE(FResolvedEntityTree);

	// Structure

	UE_API bool IsValid(FResolvedEntityId InNode) const;

	/** Number of nodes. */
	UE_API int32 Num() const;

	/** Number of template-only nodes. */
	UE_API int32 NumTemplateOnly() const;

	/** Visits the roots in the store's root order. */
	UE_API void ForEachRoot(TFunctionRef<void(FResolvedEntityId Root)> InVisitor) const;

	/**
	 * Visits the node's children, in the order GetResolvedChildren lists them: the store's order, which is not part of a node's key or
	 * values, so a change of order alone is not reported (OnChanged). A consumer that shows children sorts them, as the viewer sorts by name.
	 */
	UE_API void ForEachChild(FResolvedEntityId InNode, TFunctionRef<void(FResolvedEntityId Child)> InVisitor) const;

	/** Visits the node and its descendants, parents before children. Allocates nothing. */
	UE_API void ForEachInSubtree(FResolvedEntityId InNode, TFunctionRef<void(FResolvedEntityId Descendant)> InVisitor) const;

	/** Visits every node, parents before children, with its depth (0 for a root). */
	UE_API void ForEachDepthFirst(TFunctionRef<void(FResolvedEntityId Node, int32 Depth)> InVisitor) const;

	/** The parent node, unset for a root or an invalid handle. */
	UE_API FResolvedEntityId GetParent(FResolvedEntityId InNode) const;

	// Node fields

	/** The leaf name, with its number (the entity's unique suffix). */
	UE_API FName GetName(FResolvedEntityId InNode) const;

	/** The store entity the node is bound to; unset for a template-only node. May read invalid in the store between a store change and the flush. */
	UE_API FEntityMetaDataId GetStoreEntityId(FResolvedEntityId InNode) const;

	/** Whether the node is bound to a store entity (a stored node). */
	UE_API bool HasStoreEntity(FResolvedEntityId InNode) const;

	/** The class of the prefab whose instance the node is, when the node's own class has class metadata (an instance root); empty otherwise. */
	UE_API FTopLevelAssetPath GetOwnPrefabClass(FResolvedEntityId InNode) const;

	// Lookups

	/** The child of InParent named InName, unset when there is none. */
	UE_API FResolvedEntityId FindChild(FResolvedEntityId InParent, FName InName) const;

	/** The node bound to the store entity, unset when none is (loading does not create it, or the tree was not flushed since it was added). */
	UE_API FResolvedEntityId FindByStoreEntity(FEntityMetaDataId InStoreEntityId) const;

	/**
	 * The node at the resolved path InPath (GetPath), unset when no node has that path: the nearest store entity with a node on InPath's outer
	 * chain, then down the names under it (FindChild). A store entity with no node (loading does not create it) is passed over: a
	 * template-only node of the same name may hold its path. Costs one store lookup per outer level.
	 *
	 * Example: Truck_1.Trailer, where Trailer is template-only under Truck_1's stored node: Truck_1's node, then its child Trailer. A
	 * consumer that follows the editor's selection finds the node of a selected entity from the entity's path (FSoftObjectPath of the
	 * object).
	 */
	UE_API FResolvedEntityId FindByPath(const FSoftObjectPath& InPath) const;

	/**
	 * The node's resolved path: the path of its nearest stored node (the node itself, or an ancestor), extended by the names under that node.
	 *
	 * For a handle that is invalid or bound to a store entity that reads invalid:
	 *   - empty for an invalid handle;
	 *   - a stored node whose store entity reads invalid (between a store change and the flush) counts as a name: the path is taken from the
	 *     nearest ancestor whose store entity reads valid, or from the root's path as it was last bound.
	 *
	 * Example: Truck_1.Trailer, where Trailer is template-only under Truck_1's stored node: Truck_1's path, then ".Trailer".
	 */
	UE_API FSoftObjectPath GetPath(FResolvedEntityId InNode) const;

	// Derived data

	/**
	 * The node's value of the provider, computed and cached on the first call, and again after a flush dropped it.
	 *
	 * Results:
	 *   - the reference is valid until the next flush (a store rebuild flushes at once when nothing listens to the tree, OnStoreRebuilt): copy
	 *     the value to keep it;
	 *   - Unavailable for an invalid handle, and for a provider refused at its registration (GetProviderIndex).
	 *
	 * @todo_sg_metadata keep a provider's previous value through a batch, for the dropped and removed nodes (GetPrevious, SetKeepPrevious), with
	 * the world bounds provider and its first consumer, the streaming spatial hash
	 */
	template <typename TProvider>
	const TResolvedEntityValue<typename TProvider::FValue>& Get(FResolvedEntityId InNode);

	/** The node's cached value of the provider, or null when it is not cached. Never computes. */
	template <typename TProvider>
	const TResolvedEntityValue<typename TProvider::FValue>* FindCached(FResolvedEntityId InNode) const;

	/**
	 * Visits every provider registered in the process: FWorldTransformProvider from module load, and any a module registers through
	 * GetProviderIndex. The registered providers are the same for every tree.
	 */
	UE_API static void ForEachRegisteredProvider(TFunctionRef<void(const FResolvedEntityProviderInfo& Info)> InVisitor);

	const FEntityMetaDataStore& GetStore() const
	{
		return Store;
	}

	UE_API UEntityClassMetaData* GetClassMetaData() const;

	/** Bytes held by the nodes, the lookups and the provider caches. */
	UE_API SIZE_T GetAllocatedSize() const;

	// Updates

	/**
	 * Whether the tree is building, flushing, broadcasting one of its events, computing a provider's value in Get, or calling the visitor of
	 * one of its ForEach functions: Build and FlushPendingChanges are refused then, and the tree must not be destroyed (the function on the
	 * stack goes on with the tree once the listeners, the provider or the visitor return).
	 */
	UE_API bool IsUpdating() const;

	/** Whether a store change was received since the last flush. */
	UE_API bool HasPendingChanges() const;

	/**
	 * Applies the store changes received since the last flush.
	 *
	 * Steps:
	 *   - relists the places they name;
	 *   - binds the kept nodes to their store entities;
	 *   - deletes and creates nodes;
	 *   - drops the provider values they reach;
	 *   - then broadcasts OnChanged when the batch changed something (FResolvedEntityTreeChanges::IsEmpty), or OnRebuilt after a store rebuild.
	 *
	 * It does nothing, or is refused, in these cases:
	 *   - nothing before Build, or with no store change received;
	 *   - refused with an ensure while this tree is updating (IsUpdating: a flush, a broadcast, or a provider's compute).
	 */
	UE_API void FlushPendingChanges();

	// Events: the ones a consumer of entities listens to

	FOnChanged& OnChanged()
	{
		return ChangedEvent;
	}

	FOnRebuilt& OnRebuilt()
	{
		return RebuiltEvent;
	}

private:
	/** Whether anything listens to the tree's events: a consumer that keeps node handles listens to OnChanged and OnRebuilt. */
	bool HasListeners() const
	{
		return ChangedEvent.IsBound() || RebuiltEvent.IsBound();
	}

	/** Marks the tree as updating (IsUpdating) while Get has a provider compute a value; returns whether a compute already marked it. */
	UE_API bool BeginProviderCompute();

	/** Ends what BeginProviderCompute marked, given what it returned. */
	UE_API void EndProviderCompute(bool bInWasComputing);

	// Called by the tree's owner only, through FResolvedEntityTreeOwnerAccess

	/** Builds every node from the store, then broadcasts OnRebuilt (every node in Added). Nothing when already built. */
	UE_API void Build();

	UE_API bool IsBuilt() const;

	/**
	 * The store's OnChanging: captures what the flush needs while the store entities are readable. The path of each node about to be removed
	 * or moved (FResolvedEntityRemoved::Path), and the state of each node about to be updated, which the flush compares with the new one to
	 * decide bSubtree (FResolvedEntityUpdated).
	 */
	UE_API void OnStoreChanging(const FEntityMetaDataStore& InStore, const FEntityMetaDataPendingChanges& InPending);

	/** The store's change set, after the compose that follows it: added to the batch the next flush applies. */
	UE_API void OnStoreChanged(const FEntityMetaDataStore& InStore, const FEntityMetaDataChanges& InChanges);

	/**
	 * The store was rebuilt (every store entity id is new): every node is bound again by path and name, then OnRebuilt is broadcast. At the next
	 * flush when something listens to the tree; at once when nothing does and the tree is not updating, as nobody waits for OnRebuilt then and
	 * a read right after the rebuild gets the rebuilt store.
	 */
	UE_API void OnStoreRebuilt(const FEntityMetaDataStore& InStore);

	/**
	 * Whether the node is a template-only instance of a prefab whose template is already resolved on the node's path (a prefab that holds an
	 * instance of itself): the node is kept with no children, so its list of children is cut. False for an invalid handle.
	 *
	 * Read by the node readers (Private::FResolvedEntityTreeInternalAccess), which answer Unavailable for the children of such a node.
	 */
	UE_API bool IsRecursivePrefabInstance(FResolvedEntityId InNode) const;

	struct FImpl;
	friend struct FResolvedEntityTreeUpdate;
	friend struct Private::FResolvedEntityTreeInternalAccess;
	friend struct FResolvedEntityTreeOwnerAccess;
	/** The tests' access to state no consumer reads (declared with the tests, defined with the tree). */
	friend struct FResolvedEntityTreeTestAccess;

	UE_API Private::FResolvedEntityProviderCache& FindOrAddProviderCache(int32 InProviderIndex);
	UE_API const Private::FResolvedEntityProviderCache* FindProviderCache(int32 InProviderIndex) const;

	const FEntityMetaDataStore& Store;
	TUniquePtr<FImpl> Impl;
	FOnChanged ChangedEvent;
	FOnRebuilt RebuiltEvent;
};

/**
 * The functions of an FResolvedEntityTree that only the tree's owner calls: the owner builds the tree and forwards the events of the tree's
 * store to it. The owner is UEntityWorldMetaDataResolvedTree for an editor world, or a test for a hand-made store. A consumer of the tree
 * calls none of them: it reads the tree and listens to its events.
 */
struct FResolvedEntityTreeOwnerAccess
{
	static void Build(FResolvedEntityTree& InOutTree)
	{
		InOutTree.Build();
	}

	static bool IsBuilt(const FResolvedEntityTree& InTree)
	{
		return InTree.IsBuilt();
	}

	static void OnStoreChanging(FResolvedEntityTree& InOutTree, const FEntityMetaDataStore& InStore, const FEntityMetaDataPendingChanges& InPending)
	{
		InOutTree.OnStoreChanging(InStore, InPending);
	}

	static void OnStoreChanged(FResolvedEntityTree& InOutTree, const FEntityMetaDataStore& InStore, const FEntityMetaDataChanges& InChanges)
	{
		InOutTree.OnStoreChanged(InStore, InChanges);
	}

	static void OnStoreRebuilt(FResolvedEntityTree& InOutTree, const FEntityMetaDataStore& InStore)
	{
		InOutTree.OnStoreRebuilt(InStore);
	}
};

namespace Private
{

template <typename TProvider>
FString DescribeProviderValue(FResolvedEntityTree& InOutTree, FResolvedEntityId InNode)
{
	const TResolvedEntityValue<typename TProvider::FValue>& Value = InOutTree.Get<TProvider>(InNode);
	FString Text = FString::Printf(TEXT("%s (%s)"), Read::LexToString(Value.Status), *UE::EntityMetaData::LexToString(Value.Issues));
	if (Value.HasOutput())
	{
		Text += TEXT(" ");
		Text += TProvider::ToString(Value.Value);
	}
	return Text;
}

} // namespace Private

template <typename TProvider>
const TResolvedEntityValue<typename TProvider::FValue>& FResolvedEntityTree::Get(FResolvedEntityId InNode)
{
	using FCache = Private::TResolvedEntityProviderCache<typename TProvider::FValue>;
	static const TResolvedEntityValue<typename TProvider::FValue> Unavailable{ { EReadStatus::Unavailable } };
	const int32 ProviderIndex = Private::GetProviderIndex<TProvider>();
	if (!IsValid(InNode) || ProviderIndex == INDEX_NONE)
	{
		return Unavailable;
	}
	// Sized by the tree to every node slot (FindOrAddProviderCache, each flush): a Compute reading other nodes of the same provider does not
	// move the values
	FCache& Cache = static_cast<FCache&>(FindOrAddProviderCache(ProviderIndex));
	if (const TResolvedEntityValue<typename TProvider::FValue>* Cached = Cache.Find(InNode))
	{
		return *Cached;
	}
	TResolvedEntityValue<typename TProvider::FValue> Computed;
	// Updating while the provider computes: what runs at the end of a use scope inside the compute (a turn-off of the metadata, a store
	// rebuild) can neither flush the tree nor destroy it, so the cache and the value added to it below stay valid
	const bool bWasComputing = BeginProviderCompute();
	TProvider::Compute(*this, InNode, Computed);
	EndProviderCompute(bWasComputing);
	return Cache.Add(InNode, MoveTemp(Computed));
}

template <typename TProvider>
const TResolvedEntityValue<typename TProvider::FValue>* FResolvedEntityTree::FindCached(FResolvedEntityId InNode) const
{
	using FCache = Private::TResolvedEntityProviderCache<typename TProvider::FValue>;
	const FCache* Cache = static_cast<const FCache*>(FindProviderCache(Private::GetProviderIndex<TProvider>()));
	return Cache != nullptr && IsValid(InNode) ? Cache->Find(InNode) : nullptr;
}

} // namespace UE::EntityMetaData::Read

#undef UE_API
