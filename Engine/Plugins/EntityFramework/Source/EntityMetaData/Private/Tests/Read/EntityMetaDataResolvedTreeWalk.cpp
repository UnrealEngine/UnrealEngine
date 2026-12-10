// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*
 * The recomputed walk of a store's resolved tree (from the store's roots down, GetResolvedChildren at every entity), the oracle a resolved
 * entity tree is compared with (Read::Private::CompareTreeWithWalk, which the tree runs after each update while an automation test runs or with
 * SceneGraph.EntityMetaData.ResolvedTree.VerifyAfterFlush on).
 */

#if WITH_DEV_AUTOMATION_TESTS

#include "Tests/Read/EntityMetaDataResolvedTreeWalk.h"

#include "EntityClassMetaData.h"
#include "EntityMetaDataLog.h"
#include "Compose/EntityMetaDataInheritanceChain.h"
#include "Read/EntityMetaDataResolvePrivate.h"
#include "Read/EntityMetaDataReadersPrivate.h"
#include "MetaData/GeneratedStructs/EntityMetaDataGeneratedStructs.h"
#include "MetaData/Read/TransformComponentMetaData.h"
#include "Misc/StringBuilder.h"
#include "Read/EntityMetaDataNodeReaders.h"
#include "Read/EntityMetaDataResolvedEntityTreePrivate.h"
#include "MetaData/GeneratedStructs/EntityMetaDataGeneratedStructsInvalidation.h"
#include "Read/EntityMetaDataNodeReadersPrivate.h"
#include "Read/EntityMetaDataWorldProviders.h"

namespace UE::EntityMetaData
{

/** An entity of the walk: InChains holds its chain and its ancestors' chains, the store's root first (InChains.Last() is the entity's). */
using FWalkVisitor = TFunctionRef<void(TConstArrayView<const Compose::Private::FPrefabInheritanceChain*> InChains, const FSoftObjectPath& InPath)>;

/**
 * The path of InChild, a resolved child of the entity at InParentPath: its record's path, or for a template-only child (which has no export)
 * where it would be, the parent's path extended by its name.
 *
 * Example: Truck_1, an instance of a prefab P_Truck placed in a map M, and Trailer, a child entity P_Truck's template gained after map M
 * was saved (template-only): Truck_1's path in map M, then ".Trailer".
 */
static FSoftObjectPath MakeChildPath(const FSoftObjectPath& InParentPath, const Compose::Private::FPrefabInheritanceChain& InChild)
{
	if (InChild.HasStoreEntity())
	{
		return InChild.GetStore().GetEntityPath(InChild.StoreEntityId);
	}
	TStringBuilder<256> SubPath;
	SubPath << InParentPath.GetSubPathString();
	if (SubPath.Len() > 0)
	{
		SubPath << TEXT('.');
	}
	SubPath << InChild.Name;
	return FSoftObjectPath::ConstructFromAssetPathAndSubpath(InParentPath.GetAssetPath(), SubPath.ToString());
}

/**
 * Visits the resolved tree of InStore at any depth, parents before children: the walk of the resolved tree from scratch, each entity's
 * chain (and its ancestors') valid for the visitor's call only.
 *
 * A template-only prefab instance root whose class an ancestor on the path already expands (a prefab holding an instance of itself) is
 * visited with a warning, but its children are not.
 */
static void ForEachResolvedEntityRecomputed(const FEntityMetaDataStore& InStore, UEntityClassMetaData* InClassMetaData, FWalkVisitor InVisitor)
{
	check(IsInGameThread());
	// The walk holds every level's children across the visitor, which may load (the materials reader): what would free them waits
	const FMetaDataUseScope UseScope;

	// The record tree is finite, but a template-only subtree is read from a prefab's template store, and from a further one at each nested
	// instance root, so whether the recursion ends depends on content: a prefab whose template holds an instance of itself, directly or
	// through other prefabs, describes an endless tree. A template-only instance root whose class is already expanded on the current path is
	// that cycle: it is reported and not descended into. There is no depth limit.
	// Records are not tracked: the store's records form a tree, and a record can be an instance of a class entered further up the path
	// (an instance placed under another instance of its prefab, or under an instance of a prefab that holds its prefab) with no cycle.
	TArray<const FEntityClassMetaData*, TInlineAllocator<8>> TemplateRootsOnPath;
	TArray<const Compose::Private::FPrefabInheritanceChain*, TInlineAllocator<16>> ChainsOnPath;
	TFunction<void(const Compose::Private::FPrefabInheritanceChain&, const FSoftObjectPath&)> Visit = [InClassMetaData, &InVisitor, &Visit, &TemplateRootsOnPath, &ChainsOnPath](const Compose::Private::FPrefabInheritanceChain& Entity, const FSoftObjectPath& Path)
	{
		ChainsOnPath.Push(&Entity);
		InVisitor(ChainsOnPath, Path);

		const bool bTemplateRoot = !Entity.HasStoreEntity() && !Entity.LevelPaths.IsEmpty() && Entity.LevelPaths.Last().TemplateEntityPath.IsEmpty();
		bool bDescend = true;
		if (bTemplateRoot)
		{
			const FEntityClassMetaData* OwnClass = Entity.LevelPaths.Last().PrefabMetaData;
			if (TemplateRootsOnPath.Contains(OwnClass))
			{
				UE_LOGF(LogEntityMetaData, Warning, "Not resolving below '%ls': it is an instance of '%ls', whose template is already being resolved above it (a prefab that holds an instance of itself).", *Path.ToString(), *OwnClass->ClassPath.ToString());
				bDescend = false;
			}
			else
			{
				TemplateRootsOnPath.Push(OwnClass);
			}
		}

		if (bDescend)
		{
			TArray<Compose::Private::FPrefabInheritanceChain> Children;
			Read::GetResolvedChildren(Entity, InClassMetaData, Children);
			TSet<FName, DefaultKeyFuncs<FName>, TInlineSetAllocator<16>> SeenNames;
			for (const Compose::Private::FPrefabInheritanceChain& Child : Children)
			{
				// The first child of a name is kept, the second is left out with its subtree, as the tree does (MatchChild)
				bool bAlreadySeen = false;
				SeenNames.Add(Child.Name, &bAlreadySeen);
				if (!bAlreadySeen)
				{
					Visit(Child, MakeChildPath(Path, Child));
				}
			}
			if (bTemplateRoot)
			{
				TemplateRootsOnPath.Pop();
			}
		}
		ChainsOnPath.Pop();
	};

	TArray<FEntityMetaDataId> Roots;
	InStore.ForEachRoot([&Roots](FEntityMetaDataId Root)
	{
		Roots.Add(Root);
	});
	TSet<FName> SeenRootNames;
	for (const FEntityMetaDataId Root : Roots)
	{
		// A root loading does not create is not resolved, as a child of the same issues is not (GetResolvedChildren)
		if (EnumHasAnyFlags(InStore.GetEntityIssues(Root), EIssue::ClassMissing | EIssue::TemplateChildMissing))
		{
			continue;
		}
		const Compose::Private::FPrefabInheritanceChain RootChain = Compose::Private::MakeInheritanceChain(InStore, Root, InClassMetaData);
		// The first root of a name is kept, the second is left out with its subtree, as the tree does (roots are keyed by name like children)
		bool bAlreadySeen = false;
		SeenRootNames.Add(RootChain.Name, &bAlreadySeen);
		if (!bAlreadySeen)
		{
			Visit(RootChain, InStore.GetEntityPath(Root));
		}
	}
}

/**
 * The world transform of a walked entity from its chain and its ancestors' (InChains, the store's root first): the local transforms of the
 * entity and of every ancestor, composed parent first (Local * ParentWorld), with the status the node readers give (BuildWorldTransform).
 */
static Read::FReadResult BuildWalkedWorldTransform(TConstArrayView<const Compose::Private::FPrefabInheritanceChain*> InChains, UEntityClassMetaData* InClassMetaData, FTransform& OutWorld)
{
	Read::FReadResult World;
	World.Issues = Read::GetResolvedEntityIssues(*InChains.Last(), InClassMetaData);
	// The entity's own issues may stop the read: NotPresent ends it, Unavailable still folds the ancestors' issues and unavailable fields
	const bool bStoppedByOwnIssues = Read::Private::PrepareRecordToRead(nullptr, World) == nullptr;
	if (bStoppedByOwnIssues && World.Status == Read::EReadStatus::NotPresent)
	{
		return World;
	}
	if (!bStoppedByOwnIssues)
	{
		World.Status = Read::EReadStatus::Valid;
	}
	TArray<FTransform, TInlineAllocator<16>> Locals;
	// Stopped by its own issues, the entity's own local transform is not read: only its ancestors' are
	for (int32 Index = InChains.Num() - (bStoppedByOwnIssues ? 2 : 1); Index >= 0; --Index)
	{
		FEntityMetaDataTransformComponentValues Local;
		const Read::FReadResult LocalResult = Read::ReadComponentValues(*InChains[Index], InClassMetaData, Local);
		if (Index == InChains.Num() - 1 && LocalResult.Status == Read::EReadStatus::NotPresent)
		{
			World.Status = Read::EReadStatus::NotPresent;
			return World;
		}
		Read::Private::FoldReadResult(LocalResult, World);
		if (LocalResult.HasOutput())
		{
			Read::Private::FoldTransformOrigin(Local, World);
			Locals.Add(Local.LocalTransform);
		}
	}
	if (World.Status == Read::EReadStatus::Unavailable)
	{
		World.ResetStaleEntries();
		return World;
	}
	FTransform Composed = FTransform::Identity;
	for (int32 LocalIdx = Locals.Num() - 1; LocalIdx >= 0; --LocalIdx)
	{
		Composed = Locals[LocalIdx] * Composed;
	}
	OutWorld = Composed;
	return World;
}

void Read::Private::CompareTreeWithWalk(FResolvedEntityTree& InOutTree, TArray<FString>& OutDifferences)
{
	check(IsInGameThread());
	OutDifferences.Reset();
	const FEntityMetaDataStore& Store = InOutTree.GetStore();
	UEntityClassMetaData* ClassMetaData = InOutTree.GetClassMetaData();
	const FMetaDataUseScope UseScope;

	auto DescribeChain = [](const Compose::Private::FPrefabInheritanceChain& InEntityChain)
	{
		TStringBuilder<256> Text;
		for (const Compose::Private::FPrefabLevelPath& TemplatePath : InEntityChain.LevelPaths)
		{
			Text << (TemplatePath.PrefabMetaData != nullptr ? TemplatePath.PrefabMetaData->ClassPath.ToString() : FString(TEXT("<null>"))) << TEXT(":");
			for (const FName Name : TemplatePath.TemplateEntityPath)
			{
				Text << TEXT("/") << Name;
			}
			Text << TEXT(" ");
		}
		return FString(Text.ToString());
	};
	auto DescribeWorld = [](EReadStatus InStatus, EIssue InIssues)
	{
		return FString::Printf(TEXT("%s (%s)"), Read::LexToString(InStatus), *UE::EntityMetaData::LexToString(InIssues));
	};
	// A read result's stale entries and unavailable fields as text (GetStaleEntryTexts, then each unavailable path's text)
	auto DescribeFields = [](const FReadResult& InResult)
	{
		TArray<FString> Unavailable;
		for (const FEntityMetaDataRecordPath& Path : InResult.UnavailableFields)
		{
			Unavailable.Add(Path.ToString());
		}
		return FString::Printf(TEXT("stale [%s] unavailable [%s]"), *FString::Join(InResult.GetStaleEntryTexts(), TEXT(", ")), *FString::Join(Unavailable, TEXT(", ")));
	};
	// Whether two read results list the same stale entries (each of the three lists, in order) and the same unavailable fields
	auto SameFields = [](const FReadResult& A, const FReadResult& B)
	{
		return A.StaleFields == B.StaleFields && A.UnresolvedComponents == B.UnresolvedComponents && A.StaleSources == B.StaleSources && A.UnavailableFields == B.UnavailableFields;
	};

	struct FWalked
	{
		FString ParentPath;
		FName Name;
		int32 Depth = 0;
		FEntityMetaDataId StoreEntityId;
		FTopLevelAssetPath OwnClass;
		bool bRecursivePrefabInstance = false;
		FString Chain;
		EIssue Issues = EIssue::None;
		EReadStatus WorldStatus = EReadStatus::NotPresent;
		EIssue WorldIssues = EIssue::None;
		// The world transform's stale entries and unavailable fields (its status and issues are WorldStatus and WorldIssues)
		FReadResult WorldFields;
		FTransform World;
	};
	TMap<FString, FWalked> Walked;
	// Each parent's children in the walk's order, by the parent's path (the roots under the empty path)
	TMap<FString, TArray<FString>> WalkedChildren;
	TArray<FString> PathByDepth;
	TArray<TPair<int32, FTopLevelAssetPath>> TemplateRootsOnPath;
	ForEachResolvedEntityRecomputed(Store, ClassMetaData, [&](TConstArrayView<const Compose::Private::FPrefabInheritanceChain*> InChains, const FSoftObjectPath& InPath)
	{
		const Compose::Private::FPrefabInheritanceChain& Entity = *InChains.Last();
		const int32 Depth = InChains.Num() - 1;
		const FString Path = InPath.ToString();
		PathByDepth.SetNum(Depth + 1);
		PathByDepth[Depth] = Path;
		TemplateRootsOnPath.RemoveAll([Depth](const TPair<int32, FTopLevelAssetPath>& Entry) { return Entry.Key >= Depth; });
		FWalked Entry;
		Entry.ParentPath = Depth > 0 ? PathByDepth[Depth - 1] : FString();
		Entry.Name = Entity.Name;
		Entry.Depth = Depth;
		Entry.StoreEntityId = Entity.StoreEntityId;
		Entry.OwnClass = GetOwnPrefabClassPath(Entity);
		const bool bTemplateRoot = !Entity.HasStoreEntity() && !Entry.OwnClass.IsNull();
		Entry.bRecursivePrefabInstance = bTemplateRoot && TemplateRootsOnPath.ContainsByPredicate([&Entry](const TPair<int32, FTopLevelAssetPath>& Above) { return Above.Value == Entry.OwnClass; });
		if (bTemplateRoot && !Entry.bRecursivePrefabInstance)
		{
			TemplateRootsOnPath.Emplace(Depth, Entry.OwnClass);
		}
		Entry.Chain = DescribeChain(Entity);
		Entry.Issues = GetResolvedEntityIssues(Entity, ClassMetaData);
		const FReadResult WorldResult = BuildWalkedWorldTransform(InChains, ClassMetaData, Entry.World);
		Entry.WorldStatus = WorldResult.Status;
		Entry.WorldIssues = WorldResult.Issues;
		Entry.WorldFields = WorldResult;
		if (Walked.Contains(Path))
		{
			OutDifferences.Add(FString::Printf(TEXT("'%s': the walk visits the path twice"), *Path));
		}
		WalkedChildren.FindOrAdd(Entry.ParentPath).Add(Path);
		Walked.Add(Path, MoveTemp(Entry));
	});

	int32 NumNodes = 0;
	int32 NumTemplateOnly = 0;
	TSet<FString> TreePaths;
	InOutTree.ForEachDepthFirst([&](FResolvedEntityId Id, int32 Depth)
	{
		++NumNodes;
		NumTemplateOnly += InOutTree.HasStoreEntity(Id) ? 0 : 1;
		const FString Path = InOutTree.GetPath(Id).ToString();
		TreePaths.Add(Path);
		const FWalked* Entry = Walked.Find(Path);
		if (Entry == nullptr)
		{
			OutDifferences.Add(FString::Printf(TEXT("'%s': in the tree, not in the walk"), *Path));
			return;
		}
		const FString ParentPath = InOutTree.GetParent(Id).IsSet() ? InOutTree.GetPath(InOutTree.GetParent(Id)).ToString() : FString();
		auto Check = [&OutDifferences, &Path](bool bInSame, const TCHAR* InWhat, const FString& InTree, const FString& InWalk)
		{
			if (!bInSame)
			{
				OutDifferences.Add(FString::Printf(TEXT("'%s': %s: tree '%s', walk '%s'"), *Path, InWhat, *InTree, *InWalk));
			}
		};
		Check(ParentPath == Entry->ParentPath, TEXT("parent"), ParentPath, Entry->ParentPath);
		Check(InOutTree.GetName(Id) == Entry->Name, TEXT("name"), InOutTree.GetName(Id).ToString(), Entry->Name.ToString());
		Check(Depth == Entry->Depth, TEXT("depth"), FString::FromInt(Depth), FString::FromInt(Entry->Depth));
		Check(InOutTree.GetStoreEntityId(Id) == Entry->StoreEntityId, TEXT("record"), FString::Printf(TEXT("%d/%u"), InOutTree.GetStoreEntityId(Id).Index, InOutTree.GetStoreEntityId(Id).Serial), FString::Printf(TEXT("%d/%u"), Entry->StoreEntityId.Index, Entry->StoreEntityId.Serial));
		Check(InOutTree.GetOwnPrefabClass(Id) == Entry->OwnClass, TEXT("own class"), InOutTree.GetOwnPrefabClass(Id).ToString(), Entry->OwnClass.ToString());
		Check(Read::FResolvedEntityTreeTestAccess::IsRecursivePrefabInstance(InOutTree, Id) == Entry->bRecursivePrefabInstance, TEXT("recursive prefab instance"), Read::FResolvedEntityTreeTestAccess::IsRecursivePrefabInstance(InOutTree, Id) ? TEXT("true") : TEXT("false"), Entry->bRecursivePrefabInstance ? TEXT("true") : TEXT("false"));
		const FResolvedEntityId ByPath = InOutTree.FindByPath(InOutTree.GetPath(Id));
		Check(ByPath == Id, TEXT("find by path"), FString::Printf(TEXT("%d"), ByPath.Index), FString::Printf(TEXT("%d"), Id.Index));
		Compose::Private::FPrefabInheritanceChain Chain;
		if (!MakeNodeChain(InOutTree, Id, Chain))
		{
			OutDifferences.Add(FString::Printf(TEXT("'%s': no inheritance chain for the node"), *Path));
			return;
		}
		Check(DescribeChain(Chain) == Entry->Chain, TEXT("chain"), DescribeChain(Chain), Entry->Chain);
		const EIssue Issues = GetResolvedEntityIssues(InOutTree, Id);
		Check(Issues == Entry->Issues, TEXT("issues"), UE::EntityMetaData::LexToString(Issues), UE::EntityMetaData::LexToString(Entry->Issues));
		const TResolvedEntityValue<FTransform>& World = InOutTree.Get<FWorldTransformProvider>(Id);
		Check(World.Status == Entry->WorldStatus && World.Issues == Entry->WorldIssues, TEXT("world transform status"), DescribeWorld(World.Status, World.Issues), DescribeWorld(Entry->WorldStatus, Entry->WorldIssues));
		Check(SameFields(World, Entry->WorldFields), TEXT("world transform fields"), DescribeFields(World), DescribeFields(Entry->WorldFields));
		if (World.HasOutput() && World.Status == Entry->WorldStatus)
		{
			Check(World.Value.Equals(Entry->World, UE_KINDA_SMALL_NUMBER), TEXT("world transform"), World.Value.ToString(), Entry->World.ToString());
		}
	});
	for (const TPair<FString, FWalked>& Entry : Walked)
	{
		if (!TreePaths.Contains(Entry.Key))
		{
			OutDifferences.Add(FString::Printf(TEXT("'%s': in the walk, not in the tree"), *Entry.Key));
		}
	}

	// The order of the roots and of each node's children (ForEachRoot, ForEachChild) is the walk's: compared over the paths both have, the
	// missing ones being reported above
	auto CheckOrder = [&OutDifferences, &WalkedChildren, &TreePaths, &Walked](const FString& InParentPath, const TArray<FString>& InTreeOrder)
	{
		TArray<FString> TreeOrder = InTreeOrder.FilterByPredicate([&Walked](const FString& Path) { return Walked.Contains(Path); });
		const TArray<FString>* WalkOrderPtr = WalkedChildren.Find(InParentPath);
		const TArray<FString> WalkOrder = WalkOrderPtr != nullptr ? WalkOrderPtr->FilterByPredicate([&TreePaths](const FString& Path) { return TreePaths.Contains(Path); }) : TArray<FString>();
		if (TreeOrder != WalkOrder)
		{
			OutDifferences.Add(FString::Printf(TEXT("'%s': child order: tree '%s', walk '%s'"), InParentPath.IsEmpty() ? TEXT("(roots)") : *InParentPath, *FString::Join(TreeOrder, TEXT(", ")), *FString::Join(WalkOrder, TEXT(", "))));
		}
	};
	TArray<FString> RootOrder;
	InOutTree.ForEachRoot([&InOutTree, &RootOrder](FResolvedEntityId Root) { RootOrder.Add(InOutTree.GetPath(Root).ToString()); });
	CheckOrder(FString(), RootOrder);
	InOutTree.ForEachDepthFirst([&InOutTree, &CheckOrder](FResolvedEntityId Id, int32 Depth)
	{
		TArray<FString> ChildOrder;
		InOutTree.ForEachChild(Id, [&InOutTree, &ChildOrder](FResolvedEntityId Child) { ChildOrder.Add(InOutTree.GetPath(Child).ToString()); });
		CheckOrder(InOutTree.GetPath(Id).ToString(), ChildOrder);
	});
	if (NumNodes != InOutTree.Num() || NumTemplateOnly != InOutTree.NumTemplateOnly())
	{
		OutDifferences.Add(FString::Printf(TEXT("counters: Num %d (visited %d), NumTemplateOnly %d (visited %d)"), InOutTree.Num(), NumNodes, InOutTree.NumTemplateOnly(), NumTemplateOnly));
	}
	if (NumNodes != Walked.Num())
	{
		OutDifferences.Add(FString::Printf(TEXT("the tree has %d nodes, the walk %d entities"), NumNodes, Walked.Num()));
	}
}

} // namespace UE::EntityMetaData

#endif // WITH_DEV_AUTOMATION_TESTS
