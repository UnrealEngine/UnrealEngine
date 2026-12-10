// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*
 * FResolvedEntityTree: the nodes, the first build, the update at each flush (marks, relist, rebind), the events and the provider caches.
 */

#include "Read/EntityMetaDataResolvedEntityTree.h"

#include "Algo/Sort.h"
#include "EntityClassMetaData.h"
#include "EntityMetaDataLog.h"
#include "Compose/EntityMetaDataComposePrivate.h"
#include "Compose/EntityMetaDataInheritanceChain.h"
#include "Read/EntityMetaDataResolvePrivate.h"
#include "HAL/IConsoleManager.h"
#include "Misc/EnumClassFlags.h"
#include "Misc/Optional.h"
#include "MetaData/GeneratedStructs/EntityMetaDataGeneratedStructs.h"
#include "MetaData/Read/TransformComponentMetaData.h"
#include "Misc/StringBuilder.h"
#include "Read/EntityMetaDataResolvedEntityTreePrivate.h"
#include "MetaData/GeneratedStructs/EntityMetaDataGeneratedStructsInvalidation.h"
#include "Read/EntityMetaDataNodeReadersPrivate.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "Tests/Read/EntityMetaDataResolvedTreeWalk.h"
#endif

namespace UE::EntityMetaData
{

using Read::BuildTransformComponentValues;
using Read::FResolvedEntityId;
using Read::FResolvedEntityProviderInfo;
using Read::FResolvedEntityTree;
using Read::Private::FNodeSlot;
using Read::Private::FResolvedEntityProviderCache;

/**
 * Whether every flush, and the first build, compares the tree with a recomputed walk of the resolved tree and logs an error for each
 * difference (builds with WITH_DEV_AUTOMATION_TESTS only). Needed only outside automation tests: a running test always turns the check on.
 */
static bool bVerifyResolvedTreeAfterFlush = false;
static FAutoConsoleVariableRef CVarVerifyResolvedTreeAfterFlush(
	TEXT("SceneGraph.EntityMetaData.ResolvedTree.VerifyAfterFlush"),
	bVerifyResolvedTreeAfterFlush,
	TEXT("When on, every flush of a resolved entity tree (and its first build) compares the tree with a recomputed walk of the resolved tree (structure, paths, chains, issues, world transforms) and logs an error for each difference; the comparison exists only in builds with the dev automation tests (WITH_DEV_AUTOMATION_TESTS). On by itself while an automation test runs. Also builds the editor world's tree as soon as its store is read, in every build."));

bool Read::Private::IsVerifyResolvedTreeAfterFlushEnabled()
{
	// An automation test checks every tree it changes: a difference is an error of the test that runs
	return bVerifyResolvedTreeAfterFlush || GIsAutomationTesting;
}

namespace Read::Private
{

/**
 * The serial the next node gets: one counter for every tree of the process, never reset, so that a handle kept from a tree that is gone (a
 * closed world's) does not pass IsValid on another tree, unless the counter wrapped meanwhile (after about four billion nodes created in the
 * process) and the handle's slot received exactly its serial again. 0 is never given (a free slot).
 */
static uint32 GNextNodeSerial = 1;

static uint32 MakeNodeSerial()
{
	const uint32 Serial = GNextNodeSerial++;
	if (GNextNodeSerial == 0)
	{
		GNextNodeSerial = 1;
	}
	return Serial;
}

struct FRegisteredProvider
{
	FResolvedEntityProviderInfo Info;

	/** The provider type's name (GetGeneratedTypeName): a registration under the same name must be of the same type. */
	FString TypeName;

	TFunction<TUniquePtr<FResolvedEntityProviderCache>()> MakeCache;
};

/** Every registered provider, by provider index. */
static TArray<FRegisteredProvider>& GetRegisteredProviders()
{
	static TArray<FRegisteredProvider> Providers;
	return Providers;
}

int32 FindOrRegisterProvider(FResolvedEntityProviderInfo InInfo, const TCHAR* InTypeName, TFunction<TUniquePtr<FResolvedEntityProviderCache>()> InMakeCache)
{
	// MSVC names it "`anonymous-namespace'" (in the function signature GetGeneratedTypeName reads), clang "(anonymous namespace)": two such
	// types of one name in different files have the same type name
	const FStringView TypeName(InTypeName);
	if (!ensureMsgf(!TypeName.Contains(TEXT("anonymous-namespace")) && !TypeName.Contains(TEXT("anonymous namespace")), TEXT("Resolved entity provider '%s' of type '%s' refused: a provider type declared in an anonymous namespace is not told apart from another of the same name"), *InInfo.Name.ToString(), InTypeName))
	{
		return INDEX_NONE;
	}
	TArray<FRegisteredProvider>& Providers = GetRegisteredProviders();
	const int32 Existing = Providers.IndexOfByPredicate([&InInfo](const FRegisteredProvider& Provider) { return Provider.Info.Name == InInfo.Name; });
	if (Existing != INDEX_NONE)
	{
		// The same type asked from another module, or another type that took the name: refused, rather than given a cache of another value type
		if (!ensureMsgf(Providers[Existing].TypeName.Equals(InTypeName, ESearchCase::CaseSensitive), TEXT("Resolved entity provider '%s' of type '%s' refused: the name is taken by provider type '%s' (provider names must be unique)"), *InInfo.Name.ToString(), InTypeName, *Providers[Existing].TypeName))
		{
			return INDEX_NONE;
		}
		return Existing;
	}
	return Providers.Add(FRegisteredProvider{ MoveTemp(InInfo), FString(InTypeName), MoveTemp(InMakeCache) });
}

/** The flags of a node (FResolvedEntityNode::Flags). */
enum class EResolvedEntityNodeFlags : uint32
{
	None = 0,

	/**
	 * A template-only instance of a prefab already being resolved on the node's path: the node is kept, with no children (ListChildren lists
	 * none under it). Read through FResolvedEntityTree::IsRecursivePrefabInstance.
	 */
	RecursivePrefabInstance = 1 << 0,

	/** Matched by the listing of the relist in progress; cleared when the relist ends. */
	Seen = 1 << 1,
};
ENUM_CLASS_FLAGS(EResolvedEntityNodeFlags);

/**
 * One node of an FResolvedEntityTree: an entity of the resolved tree. Its key is (Parent, Name), Parent INDEX_NONE for a root (the tree's
 * lookup of nodes by key holds the roots too); StoreEntityId is a binding, changed when the node is bound to another record.
 */
struct FResolvedEntityNode
{
	/** The leaf name, unique suffix included. */
	FName Name;

	/** The record the node is bound to; unset for a template-only node. */
	FEntityMetaDataId StoreEntityId;

	/** Slot of the parent node; INDEX_NONE for a root. */
	FNodeSlot Parent = INDEX_NONE;

	/**
	 * Slot of the first child; INDEX_NONE for a node without children, a recursive prefab instance included (it is kept with none). The roots' list starts
	 * at the tree's FirstRoot instead.
	 */
	FNodeSlot FirstChild = INDEX_NONE;

	/**
	 * Slot of the next child of the same parent; INDEX_NONE for the last. Singly linked, because a child list is never edited in place: a
	 * relist builds the whole new order and LinkChildren links it again, and DeleteSubtree runs only from FinishRelist, for the children the
	 * relist did not list again. A link to the previous sibling would only cost memory.
	 */
	FNodeSlot NextSibling = INDEX_NONE;

	/**
	 * From the process-wide counter (MakeNodeSerial): never 0 for a node, 0 for a free slot. Copied into each handle (FResolvedEntityId), so
	 * that a handle to a deleted node never names the node created later in the same slot.
	 */
	uint32 Serial = 0;

	/** Into the tree's class table: the prefab class of an instance root; 0 when the node is not one. */
	uint32 OwnClass = 0;

	EResolvedEntityNodeFlags Flags = EResolvedEntityNodeFlags::None;

	/**
	 * UEntityClassMetaData::GetGeneration when the node's subtree was last listed or reported: when the node was created, or given an
	 * updated entry with bSubtree. A different value when the node is next updated means prefab classes were dropped since, and what the node hands
	 * down may have changed. A node whose subtree was relisted through an ancestor keeps its older value, so its next update reports bSubtree
	 * once more than needed, never once too few.
	 */
	uint32 ClassGenerationListed = 0;
};

/**
 * A node's key in the tree-wide lookup of nodes (FImpl::NodeByKey): its parent's slot and its leaf name. Children are matched by name under their
 * parent, as loading names an entity within its outer; a root likewise, with no parent (Parent INDEX_NONE). A world's tree has one root,
 * the world package's level entity.
 */
struct FNodeKey
{
	FNodeSlot Parent = INDEX_NONE;
	FName Name;

	bool operator==(const FNodeKey& Other) const = default;

	friend uint32 GetTypeHash(const FNodeKey& InKey)
	{
		return HashCombineFast(::GetTypeHash(InKey.Parent), GetTypeHash(InKey.Name));
	}
};

/** A (parent node, child name) pair a duplicate child name was reported for; the parent is unset for the root list. */
struct FReportedDuplicate
{
	FResolvedEntityId Parent;
	FName Name;

	bool operator==(const FReportedDuplicate& Other) const = default;

	friend uint32 GetTypeHash(const FReportedDuplicate& InKey)
	{
		return HashCombineFast(GetTypeHash(InKey.Parent), GetTypeHash(InKey.Name));
	}
};

/**
 * What a stored node hands down to its descendants. The flush compares the state read before a change with the state read after it: when they
 * differ, the values of the node's descendants may have changed (FResolvedEntityUpdated::bSubtree).
 *
 * Results, what the record hands down:
 *   - the local transform, as the composed record holds it before the change (compose has not run yet);
 *   - the class;
 *   - the issues.
 *
 * Read when the store first announces the node's record as updating in a batch (OnStoreChanging).
 */
struct FHandedDownState
{
	bool bHasTransform = false;
	FEntityMetaDataTransformComponentValues Transform;
	FTopLevelAssetPath ClassPath;
	EIssue Issues = EIssue::None;

	bool operator==(const FHandedDownState& Other) const
	{
		return bHasTransform == Other.bHasTransform && (!bHasTransform || (Transform.LocalTransform.Equals(Other.Transform.LocalTransform, 0.0) && Transform.bOriginSet == Other.Transform.bOriginSet)) && ClassPath == Other.ClassPath && Issues == Other.Issues;
	}
};

static FHandedDownState ReadHandedDownState(const FEntityMetaDataStore& InStore, FEntityMetaDataId InId)
{
	FHandedDownState State;
	if (const FEntityMetaDataComposedRecord* Record = InStore.FindComposedRecordIfComposed(InId))
	{
		State.bHasTransform = BuildTransformComponentValues(*Record, State.Transform);
	}
	State.ClassPath = InStore.GetClassPath(InId);
	State.Issues = InStore.GetEntityIssues(InId);
	return State;
}

} // namespace Read::Private

FTopLevelAssetPath Read::Private::GetOwnPrefabClassPath(const Compose::Private::FPrefabInheritanceChain& InEntityChain)
{
	if (InEntityChain.LevelPaths.IsEmpty() || !InEntityChain.LevelPaths.Last().TemplateEntityPath.IsEmpty() || InEntityChain.LevelPaths.Last().PrefabMetaData == nullptr)
	{
		return FTopLevelAssetPath();
	}
	return InEntityChain.LevelPaths.Last().PrefabMetaData->ClassPath;
}

/**
 * The tree's state.
 *
 * Rule: a container that can still hold a node after the node is deleted names the node by its FResolvedEntityId (slot and serial), never by
 * its bare slot.
 *   - A deleted node's slot goes to FreeNodes and the next node created takes it, in the same flush or a later one, so a bare slot would
 *     then name the new node.
 *   - By handle: the batch (kept from one store announcement to the next flush), every container a flush fills while it deletes and creates
 *     nodes (the relist context, the marks, the created nodes), LastRootPathByNode and NodeByStoreEntitySlot.
 *   - By slot: the lookup that is updated at every deletion (NodeByKey) holds slots, as the links between nodes do.
 *   - The provider caches hold the node's serial with each value.
 */
struct Read::FResolvedEntityTree::FImpl
{
	/** The store changes received since the last flush (the batch), which the next flush applies. */
	struct FPendingFlush
	{
		TArray<FEntityMetaDataId> Added;
		TArray<FEntityMetaDataId> Updated;
		TArray<FEntityMetaDataId> Reparented;
		TArray<FEntityMetaDataId> Removed;

		/** The path of each node whose record the store announced as removed or reparented, read at that announcement. */
		TMap<FResolvedEntityId, FSoftObjectPath> CapturedPaths;

		/** What each node whose record the store announced as updating handed down, read at the first such announcement of the batch. */
		TMap<FResolvedEntityId, Private::FHandedDownState> CapturedStates;

		/** The store was rebuilt: the flush binds every node again (Rebind) instead of applying the change sets. */
		bool bRebindPending = false;

		/** Something was received since the last flush (FResolvedEntityTree::HasPendingChanges). */
		bool bHasPendingChanges = false;
	};

	/** What one flush records while it relists. */
	struct FRelistContext
	{
		FResolvedEntityTreeChanges& Changes;

		/**
		 * The candidates for the Updated entries: the nodes whose values may have changed, each with bSubtree. FillUpdatedEntries keeps the
		 * ones that are still valid, were not created in this flush, and are outside the subtree of every bSubtree entry.
		 */
		TMap<FResolvedEntityId, bool> UpdatedCandidates;

		/** The nodes relisted at every depth in this flush: a mark at one of them, or under one of them, is covered. */
		TSet<FResolvedEntityId> SubtreeRelisted;

#if WITH_DEV_AUTOMATION_TESTS
		/** The nodes whose binding changed in this flush, each once, in the order they were rebound: kept for the tests (ReboundInLastFlush). */
		TSet<FResolvedEntityId> ReboundNodes;
#endif

		/** The paths read at the store's announcements, for the Removed entries. */
		const TMap<FResolvedEntityId, FSoftObjectPath>* CapturedPaths = nullptr;

		/** A rebind after a store rebuild, or the first build: every binding is new, so no updated entry is made and no node counts as rebound. */
		bool bRebinding = false;

		explicit FRelistContext(FResolvedEntityTreeChanges& InChanges)
			: Changes(InChanges)
		{
		}
	};

	TWeakObjectPtr<UEntityClassMetaData> ClassMetaData;

	TArray<Private::FResolvedEntityNode> Nodes;
	TArray<FNodeSlot> FreeNodes;

	/** Every node by its key (Private::FNodeKey): the children of each node, and the roots under INDEX_NONE. */
	TMap<Private::FNodeKey, FNodeSlot> NodeByKey;

	/** The node bound to each record, by FEntityMetaDataId::Index; checked against the node's StoreEntityId (serial included). */
	TArray<FResolvedEntityId> NodeByStoreEntitySlot;

	/**
	 * The record path of each root as last bound: GetPath of a root whose record reads invalid (a store rebuilt, or a root being removed),
	 * so that the Removed entry of a root a flush deletes keeps the root's path.
	 */
	TMap<FResolvedEntityId, FSoftObjectPath> LastRootPathByNode;
	FNodeSlot FirstRoot = INDEX_NONE;

	/** Class paths by index; index 0 is the empty path (not an instance root). Never a class metadata pointer, which a class drop frees. */
	TArray<FTopLevelAssetPath> Classes;
	TMap<FTopLevelAssetPath, uint32> ClassIndexByPath;

	int32 NumNodes = 0;
	int32 NumTemplateOnlyNodes = 0;
	bool bBuilt = false;

	FPendingFlush PendingFlush;

	/** UEntityClassMetaData::GetGeneration as of the current flush (or Build): what a node created now is listed against. */
	uint32 ClassGeneration = 0;

	bool bFlushing = false;
	bool bBroadcasting = false;
	/** A provider computes a value in Get (BeginProviderCompute). */
	bool bComputing = false;
	/**
	 * The visits in progress (ForEachRoot, ForEachChild, ForEachInSubtree, ForEachDepthFirst). A visit counts as an update of the tree
	 * (IsUpdating): it follows the links of the nodes between two calls of its visitor, and a flush changes them. A flush accepted from a
	 * visitor could delete the node being visited, and the visit would go on from the links of a deleted node.
	 *
	 * Example: ForEachDepthFirst visits Truck_1, and its visitor flushes a store change that removed Truck_1. Back from the visitor, the
	 * visit would read Truck_1's parent and next sibling from a freed slot. With the count set, that flush is refused and its changes stay
	 * pending until a flush asked for after the visit.
	 */
	int32 NumVisiting = 0;

	/** One cache per provider asked for in this tree, by provider index; null for the others. */
	TArray<TUniquePtr<Private::FResolvedEntityProviderCache>> ProviderCaches;

	/**
	 * The (parent, name) pairs a duplicate child name was reported for, so that each is reported once in the tree's life: a store rebuild binds
	 * the nodes again and keeps the parents' handles, so the warning is not repeated.
	 */
	TSet<Private::FReportedDuplicate> ReportedDuplicates;

#if WITH_DEV_AUTOMATION_TESTS
	/** The nodes the last flush rebound that are still valid (FRelistContext::ReboundNodes), for the tests (FResolvedEntityTreeTestAccess). */
	TArray<FResolvedEntityId> ReboundInLastFlush;
#endif

	FImpl();

	FResolvedEntityId MakeHandle(FNodeSlot InNodeSlot) const;

	bool IsValidSlot(FNodeSlot InNodeSlot) const;

	/** Whether InNode names a node that still exists: its slot holds a node of the same serial. */
	bool IsValidHandle(FResolvedEntityId InNode) const;

	uint32 FindOrAddClass(const FTopLevelAssetPath& InClassPath);

	/** The node bound exactly to InStoreEntityId (serial included), or INDEX_NONE. */
	FNodeSlot FindNodeByStoreEntity(FEntityMetaDataId InStoreEntityId) const;

	/** Binds the record's slot to the node in slot InNodeSlot, which exists (its serial is set). */
	void SetStoreEntitySlot(FEntityMetaDataId InStoreEntityId, FNodeSlot InNodeSlot);

	/**
	 * Clears the record's slot only while it still names the node in slot InNodeSlot, serial included: a node created for the record in the
	 * same flush may hold it already, possibly in a slot a deleted node freed.
	 */
	void ClearStoreEntitySlot(FEntityMetaDataId InStoreEntityId, FNodeSlot InNodeSlot);

	/** Creates a node keyed (InParentSlot, InName), INDEX_NONE for a root, and adds it to the lookup of nodes by key. */
	FNodeSlot CreateNode(FNodeSlot InParentSlot, FName InName, FEntityMetaDataId InStoreEntityId, uint32 InOwnClass);

	void Rebind(FNodeSlot InNodeSlot, FEntityMetaDataId InStoreEntityId, uint32 InOwnClass);

	/** Collects the node's children (the roots for INDEX_NONE), in list order. */
	void GetChildren(FNodeSlot InNodeSlot, TArray<FNodeSlot, TInlineAllocator<16>>& OutChildren) const;

	/** Makes InChildren the node's children (the roots for INDEX_NONE), in that order. */
	void LinkChildren(FNodeSlot InNodeSlot, TConstArrayView<FNodeSlot> InChildren);

	/**
	 * The node's resolved path: its nearest node bound to a valid record, extended by the names under it. A root whose record reads invalid (a
	 * store rebuilt or a root being removed) is anchored at its record path as last bound.
	 */
	FSoftObjectPath GetPath(const FEntityMetaDataStore& InStore, FNodeSlot InNodeSlot) const;

	int32 GetDepth(FNodeSlot InNodeSlot) const;

	/**
	 * The own classes of the template-only instance roots from the root down to the node in slot InNodeSlot, that node included: the classes
	 * a template-only instance root is checked against (MatchChild).
	 */
	void GatherClassesOnPath(FNodeSlot InNodeSlot, TArray<uint32, TInlineAllocator<8>>& OutClasses) const;

	/** Whether the node in slot InNodeSlot or one of its ancestors was relisted at every depth in this flush. */
	bool IsCovered(FNodeSlot InNodeSlot, const TSet<FResolvedEntityId>& InSubtreeRelisted) const;
};

Read::FResolvedEntityTree::FImpl::FImpl()
{
	Classes.Add(FTopLevelAssetPath());
}

FResolvedEntityId Read::FResolvedEntityTree::FImpl::MakeHandle(FNodeSlot InNodeSlot) const
{
	return InNodeSlot == INDEX_NONE ? FResolvedEntityId() : FResolvedEntityId{ InNodeSlot, Nodes[InNodeSlot].Serial };
}

bool Read::FResolvedEntityTree::FImpl::IsValidSlot(FNodeSlot InNodeSlot) const
{
	return Nodes.IsValidIndex(InNodeSlot) && Nodes[InNodeSlot].Serial != 0;
}

bool Read::FResolvedEntityTree::FImpl::IsValidHandle(FResolvedEntityId InNode) const
{
	return InNode.Serial != 0 && Nodes.IsValidIndex(InNode.Index) && Nodes[InNode.Index].Serial == InNode.Serial;
}

uint32 Read::FResolvedEntityTree::FImpl::FindOrAddClass(const FTopLevelAssetPath& InClassPath)
{
	if (InClassPath.IsNull())
	{
		return 0;
	}
	if (const uint32* Found = ClassIndexByPath.Find(InClassPath))
	{
		return *Found;
	}
	const uint32 Index = static_cast<uint32>(Classes.Add(InClassPath));
	ClassIndexByPath.Add(InClassPath, Index);
	return Index;
}

FNodeSlot Read::FResolvedEntityTree::FImpl::FindNodeByStoreEntity(FEntityMetaDataId InStoreEntityId) const
{
	if (!InStoreEntityId.IsSet() || !NodeByStoreEntitySlot.IsValidIndex(InStoreEntityId.Index))
	{
		return INDEX_NONE;
	}
	const FResolvedEntityId Node = NodeByStoreEntitySlot[InStoreEntityId.Index];
	return IsValidHandle(Node) && Nodes[Node.Index].StoreEntityId == InStoreEntityId ? Node.Index : INDEX_NONE;
}

void Read::FResolvedEntityTree::FImpl::SetStoreEntitySlot(FEntityMetaDataId InStoreEntityId, FNodeSlot InNodeSlot)
{
	if (!InStoreEntityId.IsSet())
	{
		return;
	}
	if (NodeByStoreEntitySlot.Num() <= InStoreEntityId.Index)
	{
		NodeByStoreEntitySlot.SetNum(InStoreEntityId.Index + 1);
	}
	NodeByStoreEntitySlot[InStoreEntityId.Index] = MakeHandle(InNodeSlot);
}

void Read::FResolvedEntityTree::FImpl::ClearStoreEntitySlot(FEntityMetaDataId InStoreEntityId, FNodeSlot InNodeSlot)
{
	if (InStoreEntityId.IsSet() && NodeByStoreEntitySlot.IsValidIndex(InStoreEntityId.Index) && NodeByStoreEntitySlot[InStoreEntityId.Index] == MakeHandle(InNodeSlot))
	{
		NodeByStoreEntitySlot[InStoreEntityId.Index] = FResolvedEntityId();
	}
}

FNodeSlot Read::FResolvedEntityTree::FImpl::CreateNode(FNodeSlot InParentSlot, FName InName, FEntityMetaDataId InStoreEntityId, uint32 InOwnClass)
{
	FNodeSlot NodeSlot;
	if (!FreeNodes.IsEmpty())
	{
		NodeSlot = FreeNodes.Pop(EAllowShrinking::No);
		Nodes[NodeSlot] = Private::FResolvedEntityNode();
	}
	else
	{
		NodeSlot = Nodes.AddDefaulted();
	}
	Private::FResolvedEntityNode& Node = Nodes[NodeSlot];
	Node.Name = InName;
	Node.StoreEntityId = InStoreEntityId;
	Node.Parent = InParentSlot;
	Node.Serial = Private::MakeNodeSerial();
	Node.OwnClass = InOwnClass;
	Node.ClassGenerationListed = ClassGeneration;
	++NumNodes;
	if (!InStoreEntityId.IsSet())
	{
		++NumTemplateOnlyNodes;
	}
	SetStoreEntitySlot(InStoreEntityId, NodeSlot);
	NodeByKey.Add(Private::FNodeKey{ InParentSlot, InName }, NodeSlot);
	return NodeSlot;
}

void Read::FResolvedEntityTree::FImpl::Rebind(FNodeSlot InNodeSlot, FEntityMetaDataId InStoreEntityId, uint32 InOwnClass)
{
	Private::FResolvedEntityNode& Node = Nodes[InNodeSlot];
	if (Node.StoreEntityId != InStoreEntityId)
	{
		ClearStoreEntitySlot(Node.StoreEntityId, InNodeSlot);
		NumTemplateOnlyNodes += (Node.StoreEntityId.IsSet() ? 0 : -1) + (InStoreEntityId.IsSet() ? 0 : 1);
		Node.StoreEntityId = InStoreEntityId;
		SetStoreEntitySlot(InStoreEntityId, InNodeSlot);
	}
	Node.OwnClass = InOwnClass;
}

void Read::FResolvedEntityTree::FImpl::GetChildren(FNodeSlot InNodeSlot, TArray<FNodeSlot, TInlineAllocator<16>>& OutChildren) const
{
	OutChildren.Reset();
	for (FNodeSlot Child = InNodeSlot == INDEX_NONE ? FirstRoot : Nodes[InNodeSlot].FirstChild; Child != INDEX_NONE; Child = Nodes[Child].NextSibling)
	{
		OutChildren.Add(Child);
	}
}

void Read::FResolvedEntityTree::FImpl::LinkChildren(FNodeSlot InNodeSlot, TConstArrayView<FNodeSlot> InChildren)
{
	FNodeSlot Previous = INDEX_NONE;
	for (const FNodeSlot Child : InChildren)
	{
		Nodes[Child].NextSibling = INDEX_NONE;
		if (Previous != INDEX_NONE)
		{
			Nodes[Previous].NextSibling = Child;
		}
		Previous = Child;
	}
	const FNodeSlot First = InChildren.IsEmpty() ? INDEX_NONE : InChildren[0];
	if (InNodeSlot == INDEX_NONE)
	{
		FirstRoot = First;
	}
	else
	{
		Nodes[InNodeSlot].FirstChild = First;
	}
}

FSoftObjectPath Read::FResolvedEntityTree::FImpl::GetPath(const FEntityMetaDataStore& InStore, FNodeSlot InNodeSlot) const
{
	if (!IsValidSlot(InNodeSlot))
	{
		return FSoftObjectPath();
	}
	// Up from the node to the nearest node whose path is known, keeping the names of the nodes passed on the way
	TArray<FName, TInlineAllocator<8>> Names;
	FSoftObjectPath Path;
	for (FNodeSlot Current = InNodeSlot; Current != INDEX_NONE; Current = Nodes[Current].Parent)
	{
		const Private::FResolvedEntityNode& Node = Nodes[Current];
		if (Node.StoreEntityId.IsSet() && InStore.IsValid(Node.StoreEntityId))
		{
			// A node bound to a record that reads valid: the store holds its path
			Path = InStore.GetEntityPath(Node.StoreEntityId);
			break;
		}
		if (Node.Parent == INDEX_NONE)
		{
			// A root whose record reads invalid (a root is never template-only): its path as last bound, or no path at all
			if (const FSoftObjectPath* RootPath = LastRootPathByNode.Find(MakeHandle(Current)))
			{
				Path = *RootPath;
			}
			break;
		}
		// A template-only node, or a node whose record reads invalid: a name under its parent's path
		Names.Add(Node.Name);
	}
	if (Path.IsNull())
	{
		// No node on the way has a known path to extend
		return FSoftObjectPath();
	}
	// Down again: each name passed, outermost first, added to the path
	for (int32 NameIdx = Names.Num() - 1; NameIdx >= 0; --NameIdx)
	{
		Path = FEntityMetaDataStore::MakeChildPath(Path, Names[NameIdx]);
	}
	return Path;
}

int32 Read::FResolvedEntityTree::FImpl::GetDepth(FNodeSlot InNodeSlot) const
{
	int32 Depth = 0;
	for (FNodeSlot Current = Nodes[InNodeSlot].Parent; Current != INDEX_NONE; Current = Nodes[Current].Parent)
	{
		++Depth;
	}
	return Depth;
}

void Read::FResolvedEntityTree::FImpl::GatherClassesOnPath(FNodeSlot InNodeSlot, TArray<uint32, TInlineAllocator<8>>& OutClasses) const
{
	OutClasses.Reset();
	for (FNodeSlot Current = InNodeSlot; Current != INDEX_NONE; Current = Nodes[Current].Parent)
	{
		if (!Nodes[Current].StoreEntityId.IsSet() && Nodes[Current].OwnClass != 0)
		{
			OutClasses.Add(Nodes[Current].OwnClass);
		}
	}
}

bool Read::FResolvedEntityTree::FImpl::IsCovered(FNodeSlot InNodeSlot, const TSet<FResolvedEntityId>& InSubtreeRelisted) const
{
	for (FNodeSlot Current = InNodeSlot; Current != INDEX_NONE; Current = Nodes[Current].Parent)
	{
		if (InSubtreeRelisted.Contains(MakeHandle(Current)))
		{
			return true;
		}
	}
	return false;
}

Read::FResolvedEntityTree::FResolvedEntityTree(const FEntityMetaDataStore& InStore, UEntityClassMetaData* InClassMetaData)
	: Store(InStore)
	, Impl(MakeUnique<FImpl>())
{
	Impl->ClassMetaData = InClassMetaData;
}

FResolvedEntityTree::~FResolvedEntityTree() = default;

/** The tree's update code, with access to the tree's private state. */
struct Read::FResolvedEntityTreeUpdate
{
	using FImpl = FResolvedEntityTree::FImpl;

	FResolvedEntityTree& Tree;
	FImpl& Impl;
	const FEntityMetaDataStore& Store;
	UEntityClassMetaData* ClassMetaData;

	explicit FResolvedEntityTreeUpdate(FResolvedEntityTree& InTree);

	/** Deletes the node and its subtree, children before parents, each into the Removed entries. Does not unlink the node from its parent's list. */
	void DeleteSubtree(FNodeSlot InNodeSlot, FImpl::FRelistContext& InOutContext);

	/** What BindMatchedChild did with a listed child and the existing node of its key. */
	enum class EBindResult : uint8
	{
		/** A second child of a name already listed: left out, the node keeps the first. */
		Duplicate,

		/** Bound, with its binding as it was, and a recursive prefab instance, or not, as it was. */
		Unchanged,

		/**
		 * Bound again to another store entity or prefab class, or it became or stopped being a recursive prefab instance: the child's subtree
		 * must be relisted.
		 */
		Changed,
	};

	/** What MatchChild did with one listed child. */
	struct FMatchedChild
	{
		/** The slot of the child's node, created or bound again; INDEX_NONE for a second child of a name already listed, which gets no node. */
		FNodeSlot NodeSlot = INDEX_NONE;

		/** The node was created for this child. */
		bool bCreated = false;

		/**
		 * The child's own children must be listed again: the relist is recursive, the node is new, its binding changed, or it became or
		 * stopped being a recursive prefab instance.
		 */
		bool bRelistChildren = false;

		/**
		 * The child's own prefab class when the child is a template-only instance root that is not a recursive prefab instance, 0 otherwise: the class joins
		 * the classes on the path while the child's own children are listed.
		 */
		uint32 ClassOnPath = 0;
	};

	/**
	 * Matches one listed child (InChild, listed for the node in slot InParentSlot, INDEX_NONE for the root list) with the existing node in
	 * slot InFoundSlot, the node of the same key (INDEX_NONE when none): the node is bound again, or a node is created. Lists nothing under
	 * the child: the caller does, once every child of the parent is matched (FMatchedChild::bRelistChildren).
	 */
	FMatchedChild MatchChild(FNodeSlot InParentSlot, FNodeSlot InFoundSlot, const Compose::Private::FPrefabInheritanceChain& InChild, bool bInRecursive, const TArray<uint32, TInlineAllocator<8>>& InClassesOnPath, FImpl::FRelistContext& InOutContext);

	/**
	 * Binds the existing node in slot InNodeSlot to InChild, the child listed for the node in slot InParentSlot (INDEX_NONE for the root list)
	 * under the node's key: marks it seen, binds it again when its store entity or its prefab class (InOwnClass) changed, and flags it as a
	 * recursive prefab instance, or clears that flag (bInRecursivePrefabInstance). A node already seen in this listing is a second child of the
	 * same name: it is left as it is, reported once.
	 */
	EBindResult BindMatchedChild(FNodeSlot InParentSlot, FNodeSlot InNodeSlot, const Compose::Private::FPrefabInheritanceChain& InChild, uint32 InOwnClass, bool bInRecursivePrefabInstance, FImpl::FRelistContext& InOutContext);

	/**
	 * Creates the node of InChild, the child listed for the node in slot InParentSlot (INDEX_NONE for the root list), marked seen, and flagged
	 * as a recursive prefab instance when bInRecursivePrefabInstance, into the Added entries. The slot of the new node.
	 */
	FNodeSlot CreateChild(FNodeSlot InParentSlot, const Compose::Private::FPrefabInheritanceChain& InChild, uint32 InOwnClass, bool bInRecursivePrefabInstance, FImpl::FRelistContext& InOutContext);

	void LogRecursivePrefabInstance(FNodeSlot InNodeSlot);

	/**
	 * Ends the relist of the children of the node in slot InParentSlot (the roots for INDEX_NONE): deletes the children left unseen, links
	 * InNewOrder as the children, clears the Seen flags; gives that node a candidate updated entry when its children changed.
	 */
	void FinishRelist(FNodeSlot InParentSlot, TConstArrayView<FNodeSlot> InOldChildren, TConstArrayView<FNodeSlot> InNewOrder, int32 InNumAdded, FImpl::FRelistContext& InOutContext);

	/** The resolved children of the node in slot InParentSlot (InChain is that node's chain), in list order. */
	void ListChildren(FNodeSlot InParentSlot, const Compose::Private::FPrefabInheritanceChain& InChain, TArray<Compose::Private::FPrefabInheritanceChain>& OutChildren) const;

	/** The store's roots that loading creates, each as its chain, in the store's order. */
	void ListRoots(TArray<Compose::Private::FPrefabInheritanceChain>& OutRoots) const;

	/**
	 * Lists again the resolved children of the node in slot InParentSlot (InChain is that node's chain) and matches them by name with its
	 * current children.
	 */
	void RelistChildren(FNodeSlot InParentSlot, const Compose::Private::FPrefabInheritanceChain& InChain, bool bInRecursive, TArray<uint32, TInlineAllocator<8>>& InOutClassesOnPath, FImpl::FRelistContext& InOutContext);

	/** Lists the store's roots again and matches them by name with the root nodes. */
	void RelistRoots(bool bInRecursive, FImpl::FRelistContext& InOutContext);

	/**
	 * Matches the listing InListed, in its order, with the current children of the node in slot InParentSlot (the roots for INDEX_NONE).
	 *
	 * Steps, the parent's own children are settled before anything is listed under one of them:
	 *   - each listed child takes the node of its key (InParentSlot, its name), or a new node (MatchChild);
	 *   - the old children no listed child took are deleted, and the children are linked in the listing's order (FinishRelist);
	 *   - the children of each child that needs it are listed again (RelistChildren, at every depth).
	 */
	void Relist(FNodeSlot InParentSlot, TConstArrayView<Compose::Private::FPrefabInheritanceChain> InListed, bool bInRecursive, TArray<uint32, TInlineAllocator<8>>& InOutClassesOnPath, FImpl::FRelistContext& InOutContext);

	/** One node whose children a flush lists again. */
	struct FRelistMark
	{
		/** By handle: a relist may delete a marked node and give its slot to a node it creates before the mark is reached. */
		FResolvedEntityId Node;

		/** The node's depth, 0 for a root. */
		int32 Depth = 0;

		/** Whether the relist goes down the node's whole subtree (true) or stops at its direct children (false). */
		bool bSubtree = false;
	};

	/** What a batch of store changes asks to list again. */
	struct FRelistPlan
	{
		/** The list of roots is listed again, its direct children only. */
		bool bRoots = false;

		/** The nodes whose children are listed again, each once, shallowest first. */
		TArray<FRelistMark> Nodes;
	};

	/**
	 * Turns the store entities a batch added, updated, reparented and removed into the places of the tree to list again. Changes nothing in
	 * the tree: called before the first relist of the flush, while every node is still bound as the last flush left it.
	 *
	 * Example: Truck_1's record is updated, and Crate_1's record is added under the root Level. The plan holds Level, direct children only
	 * (Crate_1 may enter them, Truck_1 may leave them), then Truck_1 with its subtree.
	 */
	FRelistPlan MakeRelistPlan(const FImpl::FPendingFlush& InBatch) const;

	/**
	 * Whether a batch updated the record of every stored node (a compose that composed the whole store again), so that one relist of the whole
	 * tree replaces a plan. Only the updated records a node is bound to are counted: an update of a record loading does not create changes
	 * no node.
	 *
	 * Example: Level is the only stored node and its child Crate_1, whose class is missing, has no node. Crate_1's record is updated: one
	 * record updated for one stored node, but not that node's record, so false.
	 */
	bool IsEveryStoredNodeUpdated(const FImpl::FPendingFlush& InBatch) const;

	/**
	 * Applies a batch: makes its relist plan (MakeRelistPlan), lists the roots again when the plan asks for it, then relists each planned
	 * node unless a subtree relist already covered it, then decides bSubtree for each updated node.
	 */
	void ApplyBatch(FImpl::FPendingFlush& InOutBatch, FImpl::FRelistContext& InOutContext);

	/** Fills the Updated entries from the context: valid, not created in this flush, none inside the subtree of a bSubtree entry. */
	void FillUpdatedEntries(FImpl::FRelistContext& InOutContext);

	/** Drops the provider values the updated entries reach. */
	void DropProviderValues(const FResolvedEntityTreeChanges& InChanges);

	/**
	 * Logs an error for each node still flagged as seen: a relist sets the flag on a parent's children while it matches them and clears it
	 * before it returns, so no node keeps it once an update is over. Runs when the check after a flush is on
	 * (IsVerifyResolvedTreeAfterFlushEnabled).
	 */
	void VerifySeenFlagsCleared() const;
};

Read::FResolvedEntityTreeUpdate::FResolvedEntityTreeUpdate(FResolvedEntityTree& InTree)
	: Tree(InTree)
	, Impl(*InTree.Impl)
	, Store(InTree.Store)
	, ClassMetaData(InTree.GetClassMetaData())
{
}

void Read::FResolvedEntityTreeUpdate::DeleteSubtree(FNodeSlot InNodeSlot, FImpl::FRelistContext& InOutContext)
{
	// A relist deletes only the children no listed child took, and lists nothing under them: neither they nor their descendants are seen
	ensureMsgf(!EnumHasAnyFlags(Impl.Nodes[InNodeSlot].Flags, Private::EResolvedEntityNodeFlags::Seen), TEXT("FResolvedEntityTree: deleting '%s', a node the relist in progress matched with a listed child"), *Impl.GetPath(Store, InNodeSlot).ToString());

	TArray<FNodeSlot, TInlineAllocator<16>> Children;
	Impl.GetChildren(InNodeSlot, Children);
	for (const FNodeSlot Child : Children)
	{
		DeleteSubtree(Child, InOutContext);
	}

	Private::FResolvedEntityNode& Node = Impl.Nodes[InNodeSlot];
	FResolvedEntityRemoved& Removed = InOutContext.Changes.Removed.AddDefaulted_GetRef();
	Removed.Id = Impl.MakeHandle(InNodeSlot);
	const FSoftObjectPath* Captured = InOutContext.CapturedPaths != nullptr ? InOutContext.CapturedPaths->Find(Removed.Id) : nullptr;
	Removed.Path = Captured != nullptr ? *Captured : Impl.GetPath(Store, InNodeSlot);

	// The node's values go with it, though no updated entry may reach it: kept, a value would hold what it holds (hidden by the serial
	// check) until the node created next in the slot computed its own
	for (const TUniquePtr<Private::FResolvedEntityProviderCache>& Cache : Impl.ProviderCaches)
	{
		if (Cache.IsValid())
		{
			Cache->Drop(InNodeSlot);
		}
	}
	Impl.ClearStoreEntitySlot(Node.StoreEntityId, InNodeSlot);
	Impl.NodeByKey.Remove(Private::FNodeKey{ Node.Parent, Node.Name });
	if (Node.Parent == INDEX_NONE)
	{
		Impl.LastRootPathByNode.Remove(Removed.Id);
	}
	--Impl.NumNodes;
	if (!Node.StoreEntityId.IsSet())
	{
		--Impl.NumTemplateOnlyNodes;
	}
	Node = Private::FResolvedEntityNode();
	Impl.FreeNodes.Add(InNodeSlot);
}

Read::FResolvedEntityTreeUpdate::FMatchedChild Read::FResolvedEntityTreeUpdate::MatchChild(FNodeSlot InParentSlot, FNodeSlot InFoundSlot, const Compose::Private::FPrefabInheritanceChain& InChild, bool bInRecursive, const TArray<uint32, TInlineAllocator<8>>& InClassesOnPath, FImpl::FRelistContext& InOutContext)
{
	const uint32 OwnClass = Impl.FindOrAddClass(Private::GetOwnPrefabClassPath(InChild));
	const bool bTemplateRoot = !InChild.HasStoreEntity() && OwnClass != 0;
	const bool bRecursivePrefabInstance = bTemplateRoot && InClassesOnPath.Contains(OwnClass);

	FMatchedChild Matched;
	Matched.NodeSlot = InFoundSlot;
	Matched.bRelistChildren = bInRecursive;
	if (Matched.NodeSlot != INDEX_NONE)
	{
		const EBindResult Bound = BindMatchedChild(InParentSlot, Matched.NodeSlot, InChild, OwnClass, bRecursivePrefabInstance, InOutContext);
		if (Bound == EBindResult::Duplicate)
		{
			return FMatchedChild();
		}
		if (!Matched.bRelistChildren && Bound == EBindResult::Changed)
		{
			Matched.bRelistChildren = true;
			InOutContext.SubtreeRelisted.Add(Impl.MakeHandle(Matched.NodeSlot));
		}
	}
	else
	{
		Matched.NodeSlot = CreateChild(InParentSlot, InChild, OwnClass, bRecursivePrefabInstance, InOutContext);
		Matched.bCreated = true;
		Matched.bRelistChildren = true;
	}
	if (InParentSlot == INDEX_NONE)
	{
		// A root is always a record: its path as bound now, for GetPath once the record reads invalid
		Impl.LastRootPathByNode.Add(Impl.MakeHandle(Matched.NodeSlot), Store.GetEntityPath(InChild.StoreEntityId));
	}
	Matched.ClassOnPath = bTemplateRoot && !bRecursivePrefabInstance ? OwnClass : 0;
	return Matched;
}

Read::FResolvedEntityTreeUpdate::EBindResult Read::FResolvedEntityTreeUpdate::BindMatchedChild(FNodeSlot InParentSlot, FNodeSlot InNodeSlot, const Compose::Private::FPrefabInheritanceChain& InChild, uint32 InOwnClass, bool bInRecursivePrefabInstance, FImpl::FRelistContext& InOutContext)
{
	if (EnumHasAnyFlags(Impl.Nodes[InNodeSlot].Flags, Private::EResolvedEntityNodeFlags::Seen))
	{
		// Two resolved children of one name: the first listed (records come first) keeps it
		bool bAlreadyReported = false;
		Impl.ReportedDuplicates.Add(Private::FReportedDuplicate{ Impl.MakeHandle(InParentSlot), InChild.Name }, &bAlreadyReported);
		if (!bAlreadyReported)
		{
			if (InParentSlot == INDEX_NONE)
			{
				UE_LOGF(LogEntityMetaData, Warning, "Resolved entity tree: the store lists two roots named '%ls'; the second is left out of the tree.", *InChild.Name.ToString());
			}
			else
			{
				UE_LOGF(LogEntityMetaData, Warning, "Resolved entity tree: '%ls' lists two children named '%ls'; the second is left out of the tree.", *Impl.GetPath(Store, InParentSlot).ToString(), *InChild.Name.ToString());
			}
		}
		return EBindResult::Duplicate;
	}
	EnumAddFlags(Impl.Nodes[InNodeSlot].Flags, Private::EResolvedEntityNodeFlags::Seen);
	if (InOutContext.bRebinding)
	{
		// A rebind after a store rebuild starts from an empty lookup by record: a node whose record id did not change is listed again too
		Impl.SetStoreEntitySlot(InChild.StoreEntityId, InNodeSlot);
	}
	const bool bRebound = Impl.Nodes[InNodeSlot].StoreEntityId != InChild.StoreEntityId || Impl.Nodes[InNodeSlot].OwnClass != InOwnClass;
	if (bRebound)
	{
		Impl.Rebind(InNodeSlot, InChild.StoreEntityId, InOwnClass);
		if (!InOutContext.bRebinding)
		{
			const FResolvedEntityId Handle = Impl.MakeHandle(InNodeSlot);
			InOutContext.UpdatedCandidates.Add(Handle, true);
#if WITH_DEV_AUTOMATION_TESTS
			InOutContext.ReboundNodes.Add(Handle);
#endif
		}
	}
	const bool bWasRecursivePrefabInstance = EnumHasAnyFlags(Impl.Nodes[InNodeSlot].Flags, Private::EResolvedEntityNodeFlags::RecursivePrefabInstance);
	if (bWasRecursivePrefabInstance != bInRecursivePrefabInstance)
	{
		Impl.Nodes[InNodeSlot].Flags ^= Private::EResolvedEntityNodeFlags::RecursivePrefabInstance;
		if (bInRecursivePrefabInstance)
		{
			LogRecursivePrefabInstance(InNodeSlot);
		}
	}
	return bRebound || bWasRecursivePrefabInstance != bInRecursivePrefabInstance ? EBindResult::Changed : EBindResult::Unchanged;
}

FNodeSlot Read::FResolvedEntityTreeUpdate::CreateChild(FNodeSlot InParentSlot, const Compose::Private::FPrefabInheritanceChain& InChild, uint32 InOwnClass, bool bInRecursivePrefabInstance, FImpl::FRelistContext& InOutContext)
{
	const FNodeSlot NodeSlot = Impl.CreateNode(InParentSlot, InChild.Name, InChild.StoreEntityId, InOwnClass);
	EnumAddFlags(Impl.Nodes[NodeSlot].Flags, Private::EResolvedEntityNodeFlags::Seen | (bInRecursivePrefabInstance ? Private::EResolvedEntityNodeFlags::RecursivePrefabInstance : Private::EResolvedEntityNodeFlags::None));
	InOutContext.Changes.Added.Add(Impl.MakeHandle(NodeSlot));
	if (bInRecursivePrefabInstance)
	{
		LogRecursivePrefabInstance(NodeSlot);
	}
	return NodeSlot;
}

void Read::FResolvedEntityTreeUpdate::LogRecursivePrefabInstance(FNodeSlot InNodeSlot)
{
	UE_LOGF(LogEntityMetaData, Warning, "Not resolving below '%ls': it is an instance of '%ls', whose template is already being resolved above it (a prefab that holds an instance of itself).", *Impl.GetPath(Store, InNodeSlot).ToString(), *Impl.Classes[Impl.Nodes[InNodeSlot].OwnClass].ToString());
}

void Read::FResolvedEntityTreeUpdate::FinishRelist(FNodeSlot InParentSlot, TConstArrayView<FNodeSlot> InOldChildren, TConstArrayView<FNodeSlot> InNewOrder, int32 InNumAdded, FImpl::FRelistContext& InOutContext)
{
	bool bChildrenChanged = InNumAdded > 0;
	for (const FNodeSlot Old : InOldChildren)
	{
		if (!EnumHasAnyFlags(Impl.Nodes[Old].Flags, Private::EResolvedEntityNodeFlags::Seen))
		{
			DeleteSubtree(Old, InOutContext);
			bChildrenChanged = true;
		}
	}
	Impl.LinkChildren(InParentSlot, InNewOrder);
	for (const FNodeSlot Child : InNewOrder)
	{
		EnumRemoveFlags(Impl.Nodes[Child].Flags, Private::EResolvedEntityNodeFlags::Seen);
	}
	if (bChildrenChanged && InParentSlot != INDEX_NONE && !InOutContext.bRebinding)
	{
		InOutContext.UpdatedCandidates.FindOrAdd(Impl.MakeHandle(InParentSlot), false);
	}
}

void Read::FResolvedEntityTreeUpdate::ListChildren(FNodeSlot InParentSlot, const Compose::Private::FPrefabInheritanceChain& InChain, TArray<Compose::Private::FPrefabInheritanceChain>& OutChildren) const
{
	OutChildren.Reset();
	// A recursive prefab instance has no children
	if (!EnumHasAnyFlags(Impl.Nodes[InParentSlot].Flags, Private::EResolvedEntityNodeFlags::RecursivePrefabInstance))
	{
		GetResolvedChildren(InChain, ClassMetaData, OutChildren);
	}
}

void Read::FResolvedEntityTreeUpdate::ListRoots(TArray<Compose::Private::FPrefabInheritanceChain>& OutRoots) const
{
	OutRoots.Reset();
	TArray<FEntityMetaDataId> StoreRoots;
	Store.ForEachRoot([&StoreRoots](FEntityMetaDataId Root)
	{
		StoreRoots.Add(Root);
	});
	OutRoots.Reserve(StoreRoots.Num());
	for (const FEntityMetaDataId Root : StoreRoots)
	{
		// A root loading does not create has no node, as GetResolvedChildren leaves out such a child: a node of it is deleted by the relist
		// (FinishRelist)
		if (EnumHasAnyFlags(Store.GetEntityIssues(Root), EIssue::ClassMissing | EIssue::TemplateChildMissing))
		{
			continue;
		}
		OutRoots.Add(Compose::Private::MakeInheritanceChain(Store, Root, ClassMetaData));
	}
}

void Read::FResolvedEntityTreeUpdate::RelistChildren(FNodeSlot InParentSlot, const Compose::Private::FPrefabInheritanceChain& InChain, bool bInRecursive, TArray<uint32, TInlineAllocator<8>>& InOutClassesOnPath, FImpl::FRelistContext& InOutContext)
{
	TArray<Compose::Private::FPrefabInheritanceChain> Children;
	ListChildren(InParentSlot, InChain, Children);
	Relist(InParentSlot, Children, bInRecursive, InOutClassesOnPath, InOutContext);
}

void Read::FResolvedEntityTreeUpdate::RelistRoots(bool bInRecursive, FImpl::FRelistContext& InOutContext)
{
	TArray<Compose::Private::FPrefabInheritanceChain> Roots;
	ListRoots(Roots);
	// A root is a record, never a template-only instance root, so never a recursive prefab instance: nothing on its path
	TArray<uint32, TInlineAllocator<8>> ClassesOnPath;
	Relist(INDEX_NONE, Roots, bInRecursive, ClassesOnPath, InOutContext);
}

void Read::FResolvedEntityTreeUpdate::Relist(FNodeSlot InParentSlot, TConstArrayView<Compose::Private::FPrefabInheritanceChain> InListed, bool bInRecursive, TArray<uint32, TInlineAllocator<8>>& InOutClassesOnPath, FImpl::FRelistContext& InOutContext)
{
	TArray<FNodeSlot, TInlineAllocator<16>> OldChildren;
	Impl.GetChildren(InParentSlot, OldChildren);

	// First the parent's own children, and nothing under them: each listed child takes the node of its key or a new node, which is flagged
	// as seen
	struct FChildToRelist
	{
		FNodeSlot NodeSlot = INDEX_NONE;
		int32 ListedIdx = INDEX_NONE;
		uint32 ClassOnPath = 0;
	};
	TArray<FNodeSlot, TInlineAllocator<16>> NewOrder;
	NewOrder.Reserve(InListed.Num());
	TArray<FChildToRelist, TInlineAllocator<16>> ChildrenToRelist;
	int32 NumAdded = 0;
	for (int32 ListedIdx = 0; ListedIdx < InListed.Num(); ++ListedIdx)
	{
		const Compose::Private::FPrefabInheritanceChain& Child = InListed[ListedIdx];
		const FNodeSlot* Found = Impl.NodeByKey.Find(Private::FNodeKey{ InParentSlot, Child.Name });
		const FMatchedChild Matched = MatchChild(InParentSlot, Found != nullptr ? *Found : INDEX_NONE, Child, bInRecursive, InOutClassesOnPath, InOutContext);
		if (Matched.NodeSlot == INDEX_NONE)
		{
			continue;
		}
		NewOrder.Add(Matched.NodeSlot);
		NumAdded += Matched.bCreated ? 1 : 0;
		if (Matched.bRelistChildren)
		{
			ChildrenToRelist.Add(FChildToRelist{ Matched.NodeSlot, ListedIdx, Matched.ClassOnPath });
		}
	}

	// Then the parent's children are settled: the old children no listed child took are deleted, the listing's order is linked, and the
	// seen flags are cleared. No node is flagged as seen past this point
	FinishRelist(InParentSlot, OldChildren, NewOrder, NumAdded, InOutContext);

	// Last, down into the children that need it. Kept by slot: FinishRelist deleted only nodes that are not among these children, and the
	// relist of one child deletes only that child's descendants, so each child still exists when its turn comes
	for (const FChildToRelist& Child : ChildrenToRelist)
	{
		if (Child.ClassOnPath != 0)
		{
			InOutClassesOnPath.Push(Child.ClassOnPath);
		}
		RelistChildren(Child.NodeSlot, InListed[Child.ListedIdx], /*bInRecursive*/ true, InOutClassesOnPath, InOutContext);
		if (Child.ClassOnPath != 0)
		{
			InOutClassesOnPath.Pop(EAllowShrinking::No);
		}
	}
}

Read::FResolvedEntityTreeUpdate::FRelistPlan Read::FResolvedEntityTreeUpdate::MakeRelistPlan(const FImpl::FPendingFlush& InBatch) const
{
	FRelistPlan Plan;
	// The marked nodes, each with whether its whole subtree is listed again (FRelistMark::bSubtree). A subtree mark is never lowered
	TMap<FResolvedEntityId, bool> Marks;
	// Marks the parent of the node in slot InNodeSlot (the list of roots for a root): the node may leave its parent's children. Takes a
	// node and follows its parent link: the parent the node has now, which the store cannot give for a removed record and no longer names for
	// a reparented one
	auto MarkParentOf = [this, &Marks, &Plan](FNodeSlot InNodeSlot)
	{
		const FNodeSlot Parent = Impl.Nodes[InNodeSlot].Parent;
		if (Parent == INDEX_NONE)
		{
			Plan.bRoots = true;
		}
		else
		{
			Marks.FindOrAdd(Impl.MakeHandle(Parent), false);
		}
	};
	// Marks the node bound to the record InStoreEntityId (the list of roots when the id is unset): the parent, in the store, of a record
	// that may enter that node's children. Takes a record, because the child has no node yet to follow a parent link from. Nothing when
	// no node is bound to InStoreEntityId: loading does not create that parent, nor what is saved under it
	auto MarkNodeOfRecord = [this, &Marks, &Plan](FEntityMetaDataId InStoreEntityId)
	{
		if (!InStoreEntityId.IsSet())
		{
			Plan.bRoots = true;
		}
		else if (const FNodeSlot Node = Impl.FindNodeByStoreEntity(InStoreEntityId); Node != INDEX_NONE)
		{
			Marks.FindOrAdd(Impl.MakeHandle(Node), false);
		}
	};

	// A removed record's node is still bound to it here (a node is bound again only by a relist), and its parent's children are listed
	// again, which deletes the node
	for (const FEntityMetaDataId Removed : InBatch.Removed)
	{
		const FNodeSlot Node = Impl.FindNodeByStoreEntity(Removed);
		if (Node != INDEX_NONE)
		{
			MarkParentOf(Node);
		}
	}
	for (const FEntityMetaDataId Added : InBatch.Added)
	{
		const FEntityMetaDataId StoreParent = Store.GetParent(Added);
		MarkNodeOfRecord(StoreParent);
		// A node of the same key (place and name; the record's name is the name its chain is listed under) is bound again, and its own
		// children may bind differently
		const FNodeSlot ParentSlot = StoreParent.IsSet() ? Impl.FindNodeByStoreEntity(StoreParent) : INDEX_NONE;
		if (!StoreParent.IsSet() || ParentSlot != INDEX_NONE)
		{
			if (const FNodeSlot* Existing = Impl.NodeByKey.Find(Private::FNodeKey{ ParentSlot, Store.GetRecord(Added).Name }))
			{
				Marks.Add(Impl.MakeHandle(*Existing), true);
			}
		}
	}
	for (const FEntityMetaDataId Updated : InBatch.Updated)
	{
		const FNodeSlot Node = Impl.FindNodeByStoreEntity(Updated);
		if (Node != INDEX_NONE)
		{
			// A prefab save reports only the instance root: template-only children may change at any depth. The parent relists too: an
			// updated record can gain or lose the issues that leave a record child out of its parent's children
			Marks.Add(Impl.MakeHandle(Node), true);
			MarkParentOf(Node);
		}
		else
		{
			// No node is bound to the updated record: loading did not create it until now (the record has EIssue::TemplateChildMissing or
			// EIssue::ClassMissing, or is saved under such a record). The update may have cleared that issue, so the record may now be one
			// of its parent's children: they are listed again, which creates the record's node
			MarkNodeOfRecord(Store.GetParent(Updated));
		}
	}
	for (const FEntityMetaDataId Reparented : InBatch.Reparented)
	{
		const FNodeSlot Node = Impl.FindNodeByStoreEntity(Reparented);
		if (Node != INDEX_NONE)
		{
			MarkParentOf(Node);
		}
		MarkNodeOfRecord(Store.GetParent(Reparented));
	}

	Plan.Nodes.Reserve(Marks.Num());
	for (const TPair<FResolvedEntityId, bool>& Mark : Marks)
	{
		Plan.Nodes.Add(FRelistMark{ Mark.Key, Impl.GetDepth(Mark.Key.Index), Mark.Value });
	}
	// Shallowest first: the subtree relist of a node also relists every marked node inside that subtree, and each of those is then skipped
	// (IsCovered), so no node is relisted twice. Nodes of one depth go by slot, so that the order of the relists, and with it the order of
	// the Added and Removed entries, does not depend on the order the batch listed its changes in
	Algo::Sort(Plan.Nodes, [](const FRelistMark& A, const FRelistMark& B) { return A.Depth != B.Depth ? A.Depth < B.Depth : A.Node.Index < B.Node.Index; });
	return Plan;
}

bool Read::FResolvedEntityTreeUpdate::IsEveryStoredNodeUpdated(const FImpl::FPendingFlush& InBatch) const
{
	const int32 NumStoredNodes = Impl.NumNodes - Impl.NumTemplateOnlyNodes;
	if (NumStoredNodes == 0 || InBatch.Updated.Num() < NumStoredNodes)
	{
		return false;
	}
	int32 NumUpdatedNodes = 0;
	for (const FEntityMetaDataId Updated : InBatch.Updated)
	{
		NumUpdatedNodes += Impl.FindNodeByStoreEntity(Updated) != INDEX_NONE ? 1 : 0;
	}
	return NumUpdatedNodes >= NumStoredNodes;
}

void Read::FResolvedEntityTreeUpdate::ApplyBatch(FImpl::FPendingFlush& InOutBatch, FImpl::FRelistContext& InOutContext)
{
	auto KeepValid = [this](TArray<FEntityMetaDataId>& InOutIds, const TSet<FEntityMetaDataId>* InExcluded)
	{
		TArray<FEntityMetaDataId> Kept;
		Kept.Reserve(InOutIds.Num());
		TSet<FEntityMetaDataId> Seen;
		for (const FEntityMetaDataId Id : InOutIds)
		{
			if (Store.IsValid(Id) && !Seen.Contains(Id) && (InExcluded == nullptr || !InExcluded->Contains(Id)))
			{
				Seen.Add(Id);
				Kept.Add(Id);
			}
		}
		InOutIds = MoveTemp(Kept);
	};
	// Concatenated change sets break the store's rules (an id added, then removed by a later broadcast; an id added, then updated): applied again
	KeepValid(InOutBatch.Added, nullptr);
	const TSet<FEntityMetaDataId> AddedSet(InOutBatch.Added);
	KeepValid(InOutBatch.Updated, &AddedSet);
	KeepValid(InOutBatch.Reparented, &AddedSet);

	// Compared per node, not per flush: a class dropped while a flush was already scheduled is followed by the recompose of its instances in
	// a later change set, whose flush must still report their subtrees. Example: a listener of the store's OnStoreChanged saves P_Truck while
	// the store cannot change; the flush already scheduled sees the new generation with no instance of P_Truck in its batch, and the next
	// flush gets Truck_1 Updated with no change of its own
	Impl.ClassGeneration = ClassMetaData != nullptr ? ClassMetaData->GetGeneration() : 0;

	// The record of every stored node updated (compose's inputs changed): one relist of the whole tree, every root a subtree entry
	if (IsEveryStoredNodeUpdated(InOutBatch))
	{
		RelistRoots(/*bInRecursive*/ true, InOutContext);
		for (FNodeSlot Root = Impl.FirstRoot; Root != INDEX_NONE; Root = Impl.Nodes[Root].NextSibling)
		{
			InOutContext.UpdatedCandidates.Add(Impl.MakeHandle(Root), true);
		}
		return;
	}

	const FRelistPlan Plan = MakeRelistPlan(InOutBatch);
	if (Plan.bRoots)
	{
		RelistRoots(/*bInRecursive*/ false, InOutContext);
	}
	for (const FRelistMark& Mark : Plan.Nodes)
	{
		// Skipped when an earlier relist of this flush deleted the node, or relisted it with a subtree
		if (!Impl.IsValidHandle(Mark.Node) || Impl.IsCovered(Mark.Node.Index, InOutContext.SubtreeRelisted))
		{
			continue;
		}
		Compose::Private::FPrefabInheritanceChain Chain;
		if (!Private::MakeNodeChain(Tree, Mark.Node, Chain))
		{
			// The node's place cannot be resolved from its nearest record: relist everything, which matches every node from the roots
			UE_LOGF(LogEntityMetaData, Verbose, "Resolved entity tree: '%ls' could not be resolved from its nearest record; the whole tree is listed again.", *Impl.GetPath(Store, Mark.Node.Index).ToString());
			RelistRoots(/*bInRecursive*/ true, InOutContext);
			break;
		}
		TArray<uint32, TInlineAllocator<8>> ClassesOnPath;
		Impl.GatherClassesOnPath(Mark.Node.Index, ClassesOnPath);
		if (Mark.bSubtree)
		{
			InOutContext.SubtreeRelisted.Add(Mark.Node);
		}
		RelistChildren(Mark.Node.Index, Chain, Mark.bSubtree, ClassesOnPath, InOutContext);
	}

	// The values of each updated stored node: the node alone, unless what it hands down may have changed
	for (const FEntityMetaDataId Updated : InOutBatch.Updated)
	{
		const FNodeSlot Node = Impl.FindNodeByStoreEntity(Updated);
		if (Node == INDEX_NONE)
		{
			continue;
		}
		const FResolvedEntityId Handle = Impl.MakeHandle(Node);
		const Private::FHandedDownState* Captured = InOutBatch.CapturedStates.Find(Handle);
		const bool bSubtree = Impl.Nodes[Node].ClassGenerationListed != Impl.ClassGeneration || Captured == nullptr || *Captured != Private::ReadHandedDownState(Store, Updated);
		bool& bEntry = InOutContext.UpdatedCandidates.FindOrAdd(Handle, bSubtree);
		bEntry |= bSubtree;
		if (bEntry)
		{
			Impl.Nodes[Node].ClassGenerationListed = Impl.ClassGeneration;
		}
	}
}

void Read::FResolvedEntityTreeUpdate::FillUpdatedEntries(FImpl::FRelistContext& InOutContext)
{
	const TSet<FResolvedEntityId> AddedNodes(InOutContext.Changes.Added);
	struct FEntry
	{
		FResolvedEntityId Node;
		int32 Depth = 0;
		bool bSubtree = false;
	};
	TArray<FEntry> Entries;
	for (const TPair<FResolvedEntityId, bool>& Candidate : InOutContext.UpdatedCandidates)
	{
		const FResolvedEntityId Node = Candidate.Key;
		const bool bSubtree = Candidate.Value;
		if (!Impl.IsValidHandle(Node) || AddedNodes.Contains(Node))
		{
			continue;
		}
		// Left out when an ancestor has a subtree entry: that entry already tells a consumer to read this node
		bool bInsideSubtreeEntry = false;
		for (FNodeSlot Ancestor = Impl.Nodes[Node.Index].Parent; Ancestor != INDEX_NONE && !bInsideSubtreeEntry; Ancestor = Impl.Nodes[Ancestor].Parent)
		{
			const FResolvedEntityId AncestorId = Impl.MakeHandle(Ancestor);
			const bool* bAncestorSubtree = InOutContext.UpdatedCandidates.Find(AncestorId);
			bInsideSubtreeEntry = bAncestorSubtree != nullptr && *bAncestorSubtree && !AddedNodes.Contains(AncestorId);
		}
		if (!bInsideSubtreeEntry)
		{
			Entries.Add(FEntry{ Node, Impl.GetDepth(Node.Index), bSubtree });
		}
	}
	// Shallowest first, so parents come before children; nodes of one depth go by slot, so that the order of the entries does not depend
	// on the order the candidates were recorded in
	Algo::Sort(Entries, [](const FEntry& A, const FEntry& B) { return A.Depth != B.Depth ? A.Depth < B.Depth : A.Node.Index < B.Node.Index; });
	for (const FEntry& Entry : Entries)
	{
		InOutContext.Changes.Updated.Add(FResolvedEntityUpdated{ Entry.Node, Entry.bSubtree });
	}
}

void Read::FResolvedEntityTreeUpdate::DropProviderValues(const FResolvedEntityTreeChanges& InChanges)
{
	const TArray<Private::FRegisteredProvider>& Providers = Private::GetRegisteredProviders();
	for (int32 ProviderIndex = 0; ProviderIndex < Impl.ProviderCaches.Num(); ++ProviderIndex)
	{
		Private::FResolvedEntityProviderCache* Cache = Impl.ProviderCaches[ProviderIndex].Get();
		if (Cache == nullptr)
		{
			continue;
		}
		if (InChanges.bAllUpdated)
		{
			Cache->Reset();
		}
		else
		{
			const bool bSubtreeAlways = Providers[ProviderIndex].Info.Invalidation == EResolvedEntityInvalidation::NodeAndSubtree;
			for (const FResolvedEntityUpdated& Updated : InChanges.Updated)
			{
				if (Updated.bSubtree || bSubtreeAlways)
				{
					Tree.ForEachInSubtree(Updated.Id, [Cache](FResolvedEntityId Descendant)
					{
						Cache->Drop(Descendant.Index);
					});
				}
				else
				{
					Cache->Drop(Updated.Id.Index);
				}
			}
		}
		// Room for the nodes this flush created, made before anything reads the values (the check, the listeners): Get never moves them
		Cache->SetNumNodeSlots(Impl.Nodes.Num());
	}
}

void Read::FResolvedEntityTreeUpdate::VerifySeenFlagsCleared() const
{
	if (!Private::IsVerifyResolvedTreeAfterFlushEnabled())
	{
		return;
	}
	for (FNodeSlot NodeSlot = 0; NodeSlot < Impl.Nodes.Num(); ++NodeSlot)
	{
		if (Impl.IsValidSlot(NodeSlot) && EnumHasAnyFlags(Impl.Nodes[NodeSlot].Flags, Private::EResolvedEntityNodeFlags::Seen))
		{
			UE_LOGF(LogEntityMetaData, Error, "Resolved entity tree: '%ls' is still flagged as seen after the update: a relist did not clear the flag.", *Impl.GetPath(Store, NodeSlot).ToString());
		}
	}
}

bool Read::FResolvedEntityTree::IsValid(FResolvedEntityId InNode) const
{
	return Impl->IsValidHandle(InNode);
}

int32 Read::FResolvedEntityTree::Num() const
{
	return Impl->NumNodes;
}

int32 Read::FResolvedEntityTree::NumTemplateOnly() const
{
	return Impl->NumTemplateOnlyNodes;
}

void Read::FResolvedEntityTree::ForEachRoot(TFunctionRef<void(FResolvedEntityId Root)> InVisitor) const
{
	check(IsInGameThread());
	// A visit counts as an update of the tree, so that a flush asked for from the visitor is refused (FImpl::NumVisiting)
	const TGuardValue<int32> VisitingGuard(Impl->NumVisiting, Impl->NumVisiting + 1);
	for (FNodeSlot Root = Impl->FirstRoot; Root != INDEX_NONE; Root = Impl->Nodes[Root].NextSibling)
	{
		InVisitor(Impl->MakeHandle(Root));
	}
}

void Read::FResolvedEntityTree::ForEachChild(FResolvedEntityId InNode, TFunctionRef<void(FResolvedEntityId Child)> InVisitor) const
{
	check(IsInGameThread());
	// A visit counts as an update of the tree, so that a flush asked for from the visitor is refused (FImpl::NumVisiting)
	const TGuardValue<int32> VisitingGuard(Impl->NumVisiting, Impl->NumVisiting + 1);
	if (!IsValid(InNode))
	{
		return;
	}
	for (FNodeSlot Child = Impl->Nodes[InNode.Index].FirstChild; Child != INDEX_NONE; Child = Impl->Nodes[Child].NextSibling)
	{
		InVisitor(Impl->MakeHandle(Child));
	}
}

void Read::FResolvedEntityTree::ForEachInSubtree(FResolvedEntityId InNode, TFunctionRef<void(FResolvedEntityId Descendant)> InVisitor) const
{
	check(IsInGameThread());
	// A visit counts as an update of the tree, so that a flush asked for from the visitor is refused (FImpl::NumVisiting)
	const TGuardValue<int32> VisitingGuard(Impl->NumVisiting, Impl->NumVisiting + 1);
	if (!IsValid(InNode))
	{
		return;
	}
	// Preorder along the child and sibling links, climbing back with the parent links: nothing allocated
	const TArray<Private::FResolvedEntityNode>& Nodes = Impl->Nodes;
	const FNodeSlot Top = InNode.Index;
	FNodeSlot Current = Top;
	while (Current != INDEX_NONE)
	{
		InVisitor(Impl->MakeHandle(Current));
		if (Nodes[Current].FirstChild != INDEX_NONE)
		{
			Current = Nodes[Current].FirstChild;
			continue;
		}
		while (Current != Top && Nodes[Current].NextSibling == INDEX_NONE)
		{
			Current = Nodes[Current].Parent;
		}
		Current = Current == Top ? INDEX_NONE : Nodes[Current].NextSibling;
	}
}

void Read::FResolvedEntityTree::ForEachDepthFirst(TFunctionRef<void(FResolvedEntityId Id, int32 Depth)> InVisitor) const
{
	check(IsInGameThread());
	// A visit counts as an update of the tree, so that a flush asked for from the visitor is refused (FImpl::NumVisiting)
	const TGuardValue<int32> VisitingGuard(Impl->NumVisiting, Impl->NumVisiting + 1);
	const TArray<Private::FResolvedEntityNode>& Nodes = Impl->Nodes;
	for (FNodeSlot Root = Impl->FirstRoot; Root != INDEX_NONE; Root = Nodes[Root].NextSibling)
	{
		int32 Depth = 0;
		FNodeSlot Current = Root;
		while (Current != INDEX_NONE)
		{
			InVisitor(Impl->MakeHandle(Current), Depth);
			if (Nodes[Current].FirstChild != INDEX_NONE)
			{
				Current = Nodes[Current].FirstChild;
				++Depth;
				continue;
			}
			while (Current != Root && Nodes[Current].NextSibling == INDEX_NONE)
			{
				Current = Nodes[Current].Parent;
				--Depth;
			}
			Current = Current == Root ? INDEX_NONE : Nodes[Current].NextSibling;
		}
	}
}

Read::FResolvedEntityId Read::FResolvedEntityTree::GetParent(FResolvedEntityId InNode) const
{
	return IsValid(InNode) ? Impl->MakeHandle(Impl->Nodes[InNode.Index].Parent) : FResolvedEntityId();
}

FName Read::FResolvedEntityTree::GetName(FResolvedEntityId InNode) const
{
	return IsValid(InNode) ? Impl->Nodes[InNode.Index].Name : NAME_None;
}

FEntityMetaDataId Read::FResolvedEntityTree::GetStoreEntityId(FResolvedEntityId InNode) const
{
	return IsValid(InNode) ? Impl->Nodes[InNode.Index].StoreEntityId : FEntityMetaDataId();
}

bool Read::FResolvedEntityTree::HasStoreEntity(FResolvedEntityId InNode) const
{
	return GetStoreEntityId(InNode).IsSet();
}

FTopLevelAssetPath Read::FResolvedEntityTree::GetOwnPrefabClass(FResolvedEntityId InNode) const
{
	return IsValid(InNode) ? Impl->Classes[Impl->Nodes[InNode.Index].OwnClass] : FTopLevelAssetPath();
}

bool Read::FResolvedEntityTree::IsRecursivePrefabInstance(FResolvedEntityId InNode) const
{
	return IsValid(InNode) && EnumHasAnyFlags(Impl->Nodes[InNode.Index].Flags, Private::EResolvedEntityNodeFlags::RecursivePrefabInstance);
}

Read::FResolvedEntityId Read::FResolvedEntityTree::FindChild(FResolvedEntityId InParent, FName InName) const
{
	if (!IsValid(InParent))
	{
		return FResolvedEntityId();
	}
	const FNodeSlot* Found = Impl->NodeByKey.Find(Private::FNodeKey{ InParent.Index, InName });
	return Found != nullptr ? Impl->MakeHandle(*Found) : FResolvedEntityId();
}

Read::FResolvedEntityId Read::FResolvedEntityTree::FindByStoreEntity(FEntityMetaDataId InStoreEntityId) const
{
	return Impl->MakeHandle(Impl->FindNodeByStoreEntity(InStoreEntityId));
}

Read::FResolvedEntityId Read::FResolvedEntityTree::FindByPath(const FSoftObjectPath& InPath) const
{
	check(IsInGameThread());
	// Up the outer chain to the nearest path whose store entity has a node, then down the names with FindChild. A store entity loading does not
	// create has no node, and a template-only node of the same name can hold its path: the lookup goes on up past it
	TArray<FName, TInlineAllocator<8>> Names;
	for (FSoftObjectPath Path = InPath; !Path.IsNull(); Path = FEntityMetaDataStore::GetOuterPath(Path))
	{
		const FEntityMetaDataId StoreEntityId = Store.FindEntity(Path);
		FResolvedEntityId Node = StoreEntityId.IsSet() ? FindByStoreEntity(StoreEntityId) : FResolvedEntityId();
		if (Node.IsSet())
		{
			for (int32 NameIdx = Names.Num() - 1; NameIdx >= 0 && Node.IsSet(); --NameIdx)
			{
				Node = FindChild(Node, Names[NameIdx]);
			}
			return Node;
		}
		// No node at this path: its leaf name, as the store names a record (FEntityRecord::Name), is looked up under the node found further up
		Names.Add(FEntityMetaDataStore::GetLeafName(Path));
	}
	return FResolvedEntityId();
}

FSoftObjectPath Read::FResolvedEntityTree::GetPath(FResolvedEntityId InNode) const
{
	check(IsInGameThread());
	return IsValid(InNode) ? Impl->GetPath(Store, InNode.Index) : FSoftObjectPath();
}

void Read::FResolvedEntityTree::ForEachRegisteredProvider(TFunctionRef<void(const FResolvedEntityProviderInfo& Info)> InVisitor)
{
	// By index: a provider's Compute, reached from a visitor (a dump describing every value), may register another provider
	for (int32 Index = 0; Index < Private::GetRegisteredProviders().Num(); ++Index)
	{
		const FResolvedEntityProviderInfo Info = Private::GetRegisteredProviders()[Index].Info;
		InVisitor(Info);
	}
}

UEntityClassMetaData* Read::FResolvedEntityTree::GetClassMetaData() const
{
	return Impl->ClassMetaData.Get();
}

SIZE_T Read::FResolvedEntityTree::GetAllocatedSize() const
{
	SIZE_T Size = Impl->Nodes.GetAllocatedSize() + Impl->FreeNodes.GetAllocatedSize() + Impl->NodeByKey.GetAllocatedSize() + Impl->NodeByStoreEntitySlot.GetAllocatedSize() + Impl->LastRootPathByNode.GetAllocatedSize() + Impl->Classes.GetAllocatedSize() + Impl->ClassIndexByPath.GetAllocatedSize();
	for (const TUniquePtr<Private::FResolvedEntityProviderCache>& Cache : Impl->ProviderCaches)
	{
		Size += Cache.IsValid() ? Cache->GetAllocatedSize() : 0;
	}
	return Size;
}

Read::Private::FResolvedEntityProviderCache& Read::FResolvedEntityTree::FindOrAddProviderCache(int32 InProviderIndex)
{
	if (Impl->ProviderCaches.Num() <= InProviderIndex)
	{
		Impl->ProviderCaches.SetNum(InProviderIndex + 1);
	}
	TUniquePtr<Private::FResolvedEntityProviderCache>& Cache = Impl->ProviderCaches[InProviderIndex];
	if (!Cache.IsValid())
	{
		Cache = Private::GetRegisteredProviders()[InProviderIndex].MakeCache();
		Cache->SetNumNodeSlots(Impl->Nodes.Num());
	}
	return *Cache;
}

const Read::Private::FResolvedEntityProviderCache* Read::FResolvedEntityTree::FindProviderCache(int32 InProviderIndex) const
{
	return Impl->ProviderCaches.IsValidIndex(InProviderIndex) ? Impl->ProviderCaches[InProviderIndex].Get() : nullptr;
}

bool Read::FResolvedEntityTree::IsBuilt() const
{
	return Impl->bBuilt;
}

bool Read::FResolvedEntityTree::IsUpdating() const
{
	return Impl->bFlushing || Impl->bBroadcasting || Impl->bComputing || Impl->NumVisiting > 0;
}

bool Read::FResolvedEntityTree::BeginProviderCompute()
{
	const bool bWasComputing = Impl->bComputing;
	Impl->bComputing = true;
	return bWasComputing;
}

void Read::FResolvedEntityTree::EndProviderCompute(bool bInWasComputing)
{
	Impl->bComputing = bInWasComputing;
}

bool Read::FResolvedEntityTree::HasPendingChanges() const
{
	return Impl->PendingFlush.bHasPendingChanges;
}

void Read::FResolvedEntityTree::Build()
{
	check(IsInGameThread());
	if (Impl->bBuilt)
	{
		return;
	}
	if (!ensureMsgf(!IsUpdating(), TEXT("FResolvedEntityTree::Build during a flush, a broadcast, a provider's compute or a visit of the tree")))
	{
		return;
	}
	Impl->bBuilt = true;
	Impl->PendingFlush = FImpl::FPendingFlush();
#if WITH_DEV_AUTOMATION_TESTS
	Impl->ReboundInLastFlush.Reset();
#endif
	UEntityClassMetaData* ClassMetaData = GetClassMetaData();
	Impl->ClassGeneration = ClassMetaData != nullptr ? ClassMetaData->GetGeneration() : 0;

	// The walk, with nodes created instead of a visitor called: a relist of the roots on an empty tree. The flags are set for the scope, so
	// that no return can leave one set. The use scope is declared before every other local with a destructor, so it ends last: what waited for
	// the metadata to be out of use runs then and may destroy this tree (the metadata turned off by a listener), and nothing of the tree is
	// read after it
	const FMetaDataUseScope UseScope;
	TGuardValue<bool> FlushingGuard(Impl->bFlushing, true);
	FResolvedEntityTreeChanges Changes;
	FImpl::FRelistContext Context(Changes);
	Context.bRebinding = true;
	FResolvedEntityTreeUpdate Update(*this);
	Update.RelistRoots(/*bInRecursive*/ true, Context);
	Changes.bAllUpdated = true;
	Update.VerifySeenFlagsCleared();
	// Still flushing while the check walks the tree: a store change the walk's loads cause goes into the next batch
	Private::VerifyAfterUpdate(*this);
	TGuardValue<bool> BroadcastingGuard(Impl->bBroadcasting, true);
	RebuiltEvent.Broadcast(*this, Changes);
}

void Read::FResolvedEntityTree::FlushPendingChanges()
{
	check(IsInGameThread());
	if (!ensureMsgf(!IsUpdating(), TEXT("FResolvedEntityTree::FlushPendingChanges during a flush, a broadcast, a provider's compute or a visit of the tree: the store changes stay pending until the next flush")))
	{
		return;
	}
	if (!IsBuilt() || !HasPendingChanges())
	{
		return;
	}

	// Held for the whole flush, broadcasts included: a class drop requested meanwhile runs once the flush is over, as the next batch. Declared
	// before every other local, so it ends last: what waited for the metadata to be out of use runs then and may destroy this tree (the
	// metadata turned off by a listener), and nothing of the tree is read after it
	const FMetaDataUseScope UseScope;
	// Set for the scope, so that no return can leave it set
	TGuardValue<bool> FlushingGuard(Impl->bFlushing, true);
	FImpl::FPendingFlush Batch = MoveTemp(Impl->PendingFlush);
	Impl->PendingFlush = FImpl::FPendingFlush();

	FResolvedEntityTreeChanges Changes;
	FImpl::FRelistContext Context(Changes);
	Context.CapturedPaths = &Batch.CapturedPaths;
	FResolvedEntityTreeUpdate Update(*this);
	const bool bRebuilt = Batch.bRebindPending;
	if (bRebuilt)
	{
		// Every record id is new: every node is bound again by key (parent and name), at every depth
		Impl->NodeByStoreEntitySlot.Reset();
		// Read before the relist: the nodes it creates are listed against it
		UEntityClassMetaData* ClassMetaData = GetClassMetaData();
		Impl->ClassGeneration = ClassMetaData != nullptr ? ClassMetaData->GetGeneration() : 0;
		Context.bRebinding = true;
		Update.RelistRoots(/*bInRecursive*/ true, Context);
		Changes.bAllUpdated = true;
	}
	else
	{
		Update.ApplyBatch(Batch, Context);
		Update.FillUpdatedEntries(Context);
	}
#if WITH_DEV_AUTOMATION_TESTS
	Impl->ReboundInLastFlush.Reset();
	for (const FResolvedEntityId Rebound : Context.ReboundNodes)
	{
		if (IsValid(Rebound))
		{
			Impl->ReboundInLastFlush.Add(Rebound);
		}
	}
#endif
	Update.DropProviderValues(Changes);
	Update.VerifySeenFlagsCleared();
	// Still flushing while the check walks the tree: a store change the walk's loads cause goes into the next batch
	Private::VerifyAfterUpdate(*this);

	if (bRebuilt || !Changes.IsEmpty())
	{
		TGuardValue<bool> BroadcastingGuard(Impl->bBroadcasting, true);
		if (bRebuilt)
		{
			RebuiltEvent.Broadcast(*this, Changes);
		}
		else
		{
			ChangedEvent.Broadcast(*this, Changes);
		}
	}
}

void Read::FResolvedEntityTree::OnStoreChanging(const FEntityMetaDataStore& InStore, const FEntityMetaDataPendingChanges& InPending)
{
	check(IsInGameThread());
	if (!Impl->bBuilt || &InStore != &Store)
	{
		return;
	}
	FImpl::FPendingFlush& Batch = Impl->PendingFlush;
	// Unset for an id no node is bound to: not in the resolved tree, or an id of a store rebuilt since (a Refresh's rescan)
	auto FindNode = [this](FEntityMetaDataId InStoreEntityId) -> FResolvedEntityId
	{
		return Impl->MakeHandle(Impl->FindNodeByStoreEntity(InStoreEntityId));
	};
	for (const FEntityMetaDataId Id : InPending.Updating)
	{
		const FResolvedEntityId Node = FindNode(Id);
		// The pre-batch values: only the first announcement of the batch captures them
		if (Node.IsSet() && !Batch.CapturedStates.Contains(Node))
		{
			Batch.CapturedStates.Add(Node, Private::ReadHandedDownState(Store, Id));
		}
	}
	for (const FEntityMetaDataId Id : InPending.Reparenting)
	{
		const FResolvedEntityId Node = FindNode(Id);
		if (Node.IsSet() && !Batch.CapturedPaths.Contains(Node))
		{
			Batch.CapturedPaths.Add(Node, Impl->GetPath(Store, Node.Index));
		}
	}
	for (const FEntityMetaDataId Id : InPending.Removing)
	{
		// The path, now: a removed id cannot be read later
		const FResolvedEntityId Node = FindNode(Id);
		if (Node.IsSet() && !Batch.CapturedPaths.Contains(Node))
		{
			Batch.CapturedPaths.Add(Node, Impl->GetPath(Store, Node.Index));
		}
	}
}

void Read::FResolvedEntityTree::OnStoreChanged(const FEntityMetaDataStore& InStore, const FEntityMetaDataChanges& InChanges)
{
	check(IsInGameThread());
	if (!Impl->bBuilt || &InStore != &Store || InChanges.IsEmpty())
	{
		return;
	}
	FImpl::FPendingFlush& Batch = Impl->PendingFlush;
	Batch.Added.Append(InChanges.Added);
	Batch.Updated.Append(InChanges.Updated);
	Batch.Reparented.Append(InChanges.Reparented);
	Batch.Removed.Append(InChanges.Removed);
	Batch.bHasPendingChanges = true;
}

void Read::FResolvedEntityTree::OnStoreRebuilt(const FEntityMetaDataStore& InStore)
{
	check(IsInGameThread());
	if (!Impl->bBuilt || &InStore != &Store)
	{
		return;
	}
	// The rebind covers whatever the batch held
	Impl->PendingFlush = FImpl::FPendingFlush();
	Impl->PendingFlush.bRebindPending = true;
	Impl->PendingFlush.bHasPendingChanges = true;
	// Nothing listens: nobody waits for OnRebuilt, so the nodes are bound again now and a read before the next flush gets the rebuilt store
	if (!HasListeners() && !IsUpdating())
	{
		FlushPendingChanges();
	}
}

#if WITH_DEV_AUTOMATION_TESTS

TArray<Read::FResolvedEntityId> Read::FResolvedEntityTreeTestAccess::GetReboundInLastFlush(const FResolvedEntityTree& InTree)
{
	return InTree.Impl->ReboundInLastFlush;
}

bool Read::FResolvedEntityTreeTestAccess::HasCapturedPath(const FResolvedEntityTree& InTree, FResolvedEntityId InNode)
{
	return InTree.Impl->PendingFlush.CapturedPaths.Contains(InNode);
}

bool Read::FResolvedEntityTreeTestAccess::HasCapturedState(const FResolvedEntityTree& InTree, FResolvedEntityId InNode)
{
	return InTree.Impl->PendingFlush.CapturedStates.Contains(InNode);
}

int32 Read::FResolvedEntityTreeTestAccess::NumCaptured(const FResolvedEntityTree& InTree)
{
	return InTree.Impl->PendingFlush.CapturedPaths.Num() + InTree.Impl->PendingFlush.CapturedStates.Num();
}

#endif // WITH_DEV_AUTOMATION_TESTS

void Read::Private::VerifyAfterUpdate(FResolvedEntityTree& InOutTree)
{
#if WITH_DEV_AUTOMATION_TESTS
	if (!IsVerifyResolvedTreeAfterFlushEnabled())
	{
		return;
	}
	// A store with records still to compose (a hand-made store a test never composes) has no values to compare yet: its readers refuse the
	// records it holds. A world store is composed before its changes reach the tree
	if (InOutTree.GetStore().NumComposeDirty() > 0)
	{
		UE_LOGF(LogEntityMetaData, Verbose, "Resolved entity tree not checked after its update: its store has %d records to compose", InOutTree.GetStore().NumComposeDirty());
		return;
	}
	TArray<FString> Differences;
	CompareTreeWithWalk(InOutTree, Differences);
	for (const FString& Difference : Differences)
	{
		UE_LOGF(LogEntityMetaData, Error, "Resolved entity tree differs from a fresh walk: %ls", *Difference);
	}
#endif
}

} // namespace UE::EntityMetaData
