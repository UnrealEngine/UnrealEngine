// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*
 * The readers for a node of a resolved entity tree: each makes the node's inheritance chain from the node and its ancestors (MakeNodeChain)
 * and runs the reader of the chain.
 */

#include "Read/EntityMetaDataNodeReaders.h"

#include "EntityClassMetaData.h"
#include "Compose/EntityMetaDataInheritanceChain.h"
#include "Compose/EntityMetaDataPrefabLevels.h"
#include "Read/EntityMetaDataResolvePrivate.h"
#include "Read/EntityMetaDataReadersPrivate.h"
#include "MetaData/GeneratedStructs/EntityMetaDataGeneratedStructs.h"
#include "MetaData/MeshComponentMetaData.h"
#include "Read/EntityMetaDataResolvedEntityTreePrivate.h"
#include "MetaData/GeneratedStructs/EntityMetaDataGeneratedStructsInvalidation.h"
#include "Read/EntityMetaDataNodeReadersPrivate.h"
#include "Read/EntityMetaDataWorldProviders.h"

namespace UE::EntityMetaData
{

using Read::EReadStatus;
using Read::FReadResult;
using Read::FResolvedEntityId;
using Read::FResolvedEntityTree;
using Read::Private::MakeNodeChain;

bool Read::Private::MakeNodeChain(const FResolvedEntityTree& InTree, FResolvedEntityId InNode, Compose::Private::FPrefabInheritanceChain& OutChain)
{
	check(IsInGameThread());
	if (!InTree.IsValid(InNode))
	{
		return false;
	}
	// The template-only nodes from the node up to its nearest stored node, innermost first: a template-only node's chain is made from its
	// parent's, down from the nearest record
	TArray<FResolvedEntityId, TInlineAllocator<8>> TemplateOnly;
	FResolvedEntityId Anchor = InNode;
	while (!InTree.HasStoreEntity(Anchor))
	{
		TemplateOnly.Add(Anchor);
		Anchor = InTree.GetParent(Anchor);
		if (!Anchor.IsSet())
		{
			return false;
		}
	}
	const FEntityMetaDataStore& Store = InTree.GetStore();
	const FEntityMetaDataId StoreEntityId = InTree.GetStoreEntityId(Anchor);
	if (!Store.IsValid(StoreEntityId))
	{
		return false;
	}
	UEntityClassMetaData* ClassMetaData = InTree.GetClassMetaData();
	OutChain = Compose::Private::MakeInheritanceChain(Store, StoreEntityId, ClassMetaData);
	for (int32 Index = TemplateOnly.Num() - 1; Index >= 0; --Index)
	{
		const FResolvedEntityId Child = TemplateOnly[Index];
		const EIssue ParentEntityIssues = Read::GetResolvedEntityIssues(OutChain, ClassMetaData);
		OutChain = Read::MakeTemplateOnlyChildChain(OutChain, ParentEntityIssues, InTree.GetName(Child), InTree.GetOwnPrefabClass(Child), ClassMetaData);
	}
	return true;
}

/** Runs InRead with the node's chain, holding the metadata in use; false (InRead not called) when the chain cannot be made. */
static bool ReadNode(const FResolvedEntityTree& InTree, FResolvedEntityId InNode, TFunctionRef<void(const Compose::Private::FPrefabInheritanceChain& Chain)> InRead)
{
	check(IsInGameThread());
	const FMetaDataUseScope UseScope;
	Compose::Private::FPrefabInheritanceChain Chain;
	if (!MakeNodeChain(InTree, InNode, Chain))
	{
		return false;
	}
	InRead(Chain);
	return true;
}

/** What a reader of a node returns when the node's chain cannot be made: Unavailable, with no issue. */
static FReadResult MakeUnavailable()
{
	FReadResult Result;
	Result.Status = EReadStatus::Unavailable;
	return Result;
}

void Read::Private::GetComposedRemovedSubObjects(const FResolvedEntityTree& InTree, FResolvedEntityId InNode, FComposedRemovedSubObjects& OutRemoved)
{
	OutRemoved = FComposedRemovedSubObjects();
	ReadNode(InTree, InNode, [&InTree, &OutRemoved](const Compose::Private::FPrefabInheritanceChain& Chain)
	{
		GetComposedRemovedSubObjects(Chain, InTree.GetClassMetaData(), OutRemoved);
	});
}

const FEntityMetaDataComposedRecord* Read::FindComposedRecord(const FResolvedEntityTree& InTree, FResolvedEntityId InNode)
{
	// The pointer is freed by the next change of the store or of the class metadata. A world store's changes and the class metadata's drops
	// wait while the metadata is in use, so the caller's FMetaDataUseScope keeps it valid past this call. The record is still returned without one
	ensureMsgf(Generated::IsMetaDataInUse(), TEXT("Read::FindComposedRecord of a tree node without an FMetaDataUseScope: the returned record may be freed by the next store change"));
	const FEntityMetaDataComposedRecord* Record = nullptr;
	ReadNode(InTree, InNode, [&InTree, &Record](const Compose::Private::FPrefabInheritanceChain& Chain)
	{
		Record = FindComposedRecord(Chain, InTree.GetClassMetaData());
	});
	return Record;
}

EIssue Read::GetResolvedEntityIssues(const FResolvedEntityTree& InTree, FResolvedEntityId InNode)
{
	EIssue Issues = EIssue::BaseUnavailable;
	ReadNode(InTree, InNode, [&InTree, &Issues](const Compose::Private::FPrefabInheritanceChain& Chain)
	{
		Issues = GetResolvedEntityIssues(Chain, InTree.GetClassMetaData());
	});
	return Issues;
}

const void* Read::FindComposedMetaData(const FResolvedEntityTree& InTree, FResolvedEntityId InNode, const UScriptStruct* InStruct)
{
	// As FindComposedRecord: the caller's FMetaDataUseScope keeps the pointer valid past this call
	ensureMsgf(Generated::IsMetaDataInUse(), TEXT("Read::FindComposedMetaData of a tree node without an FMetaDataUseScope: the returned value may be freed by the next store change"));
	const void* Value = nullptr;
	ReadNode(InTree, InNode, [&InTree, InStruct, &Value](const Compose::Private::FPrefabInheritanceChain& Chain)
	{
		Value = FindComposedMetaData(Chain, InStruct, InTree.GetClassMetaData());
	});
	return Value;
}

Read::FReadResult Read::Private::ReadComponentValues(const FResolvedEntityTree& InTree, FResolvedEntityId InNode, const UScriptStruct* InValuesStruct, void* OutValues)
{
	FReadResult Result = MakeUnavailable();
	ReadNode(InTree, InNode, [&InTree, InValuesStruct, OutValues, &Result](const Compose::Private::FPrefabInheritanceChain& Chain)
	{
		Result = ReadComponentValues(Chain, InTree.GetClassMetaData(), InValuesStruct, OutValues);
	});
	return Result;
}

Read::FReadResult Read::GetMeshAssetPath(const FResolvedEntityTree& InTree, FResolvedEntityId InNode, FSoftObjectPath& OutPath)
{
	FReadResult Result = MakeUnavailable();
	ReadNode(InTree, InNode, [&InTree, &OutPath, &Result](const Compose::Private::FPrefabInheritanceChain& Chain)
	{
		Result = GetMeshAssetPath(Chain, InTree.GetClassMetaData(), OutPath);
	});
	return Result;
}

Read::FReadResult Read::GetMeshComponentClass(const FResolvedEntityTree& InTree, FResolvedEntityId InNode, FTopLevelAssetPath& OutClass)
{
	FReadResult Result = MakeUnavailable();
	ReadNode(InTree, InNode, [&InTree, &OutClass, &Result](const Compose::Private::FPrefabInheritanceChain& Chain)
	{
		Result = GetMeshComponentClass(Chain, InTree.GetClassMetaData(), OutClass);
	});
	return Result;
}

Read::FReadResult Read::GetComponentClasses(const FResolvedEntityTree& InTree, FResolvedEntityId InNode, TArray<TPair<FName, FTopLevelAssetPath>>& OutComponents)
{
	FReadResult Result = MakeUnavailable();
	ReadNode(InTree, InNode, [&InTree, &OutComponents, &Result](const Compose::Private::FPrefabInheritanceChain& Chain)
	{
		Result = GetComponentClasses(Chain, InTree.GetClassMetaData(), OutComponents);
	});
	return Result;
}

FTopLevelAssetPath Read::Private::GetEntityClassPath(const Compose::Private::FPrefabInheritanceChain& InEntityChain, UEntityClassMetaData* InClassMetaData)
{
	check(IsInGameThread());
	if (InEntityChain.HasStoreEntity())
	{
		return InEntityChain.GetStore().GetClassPath(InEntityChain.StoreEntityId);
	}
	const FMetaDataUseScope UseScope;
	const Compose::Private::FPrefabLevels EntityLevels = Compose::Private::MakePrefabLevels(InEntityChain, InClassMetaData);
	const TConstArrayView<Compose::Private::FPrefabLevel> Levels = EntityLevels.Levels;
	return Levels.IsEmpty() ? FTopLevelAssetPath() : Levels[0].PrefabMetaData->Templates.GetClassPath(Levels[0].TemplateEntityId);
}

Read::FReadResult Read::Private::GetEntityClass(const Compose::Private::FPrefabInheritanceChain& InEntityChain, UEntityClassMetaData* InClassMetaData, FTopLevelAssetPath& OutClass)
{
	const FMetaDataUseScope UseScope;
	FReadResult Result;
	if (FindRecordToRead(InEntityChain, InClassMetaData, Result) == nullptr)
	{
		return Result;
	}
	const FTopLevelAssetPath ClassPath = GetEntityClassPath(InEntityChain, InClassMetaData);
	if (ClassPath.IsNull())
	{
		Result.Status = EReadStatus::Unavailable;
		return Result;
	}
	OutClass = ClassPath;
	Result.Status = EReadStatus::Valid;
	return Result;
}

Read::FReadResult Read::GetEntityClass(const FResolvedEntityTree& InTree, FResolvedEntityId InNode, FTopLevelAssetPath& OutClass)
{
	FReadResult Result = MakeUnavailable();
	ReadNode(InTree, InNode, [&InTree, &OutClass, &Result](const Compose::Private::FPrefabInheritanceChain& Chain)
	{
		Result = Private::GetEntityClass(Chain, InTree.GetClassMetaData(), OutClass);
	});
	return Result;
}

Read::FReadResult Read::BuildWorldTransform(FResolvedEntityTree& InOutTree, FResolvedEntityId InNode, FTransform& OutWorld)
{
	check(IsInGameThread());
	const TResolvedEntityValue<FTransform>& World = InOutTree.Get<FWorldTransformProvider>(InNode);
	if (World.HasOutput())
	{
		OutWorld = World.Value;
	}
	return World;
}

Read::FReadResult Read::ReadResolvedChildren(const FResolvedEntityTree& InTree, FResolvedEntityId InNode, TArray<FResolvedEntityId>& OutChildren)
{
	FReadResult Result = MakeUnavailable();
	ReadNode(InTree, InNode, [&InTree, InNode, &OutChildren, &Result](const Compose::Private::FPrefabInheritanceChain& Chain)
	{
		// A recursive prefab instance is kept without children (a prefab that holds an instance of itself): its list cannot be read
		if (Read::Private::FResolvedEntityTreeInternalAccess::IsRecursivePrefabInstance(InTree, InNode))
		{
			return;
		}
		// The status the chain form gives the same children; the children are the tree's, which the flush lists with the same rule
		TArray<Compose::Private::FPrefabInheritanceChain> Children;
		Result = ReadResolvedChildren(Chain, InTree.GetClassMetaData(), Children);
		if (Result.HasOutput())
		{
			OutChildren.Reset();
			InTree.ForEachChild(InNode, [&OutChildren](FResolvedEntityId Child)
			{
				OutChildren.Add(Child);
			});
		}
	});
	return Result;
}

} // namespace UE::EntityMetaData
