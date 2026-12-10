// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*
 * The node reads only the tests and the dev tools make (EntityMetaDataToolReaders.h). Compiled only with the automation tests.
 */

#if WITH_DEV_AUTOMATION_TESTS

#include "Tests/Read/EntityMetaDataToolReaders.h"

#include "Compose/EntityMetaDataComposePrivate.h"
#include "Compose/EntityMetaDataInheritanceChain.h"
#include "EntityClassMetaData.h"
#include "EntityMetaDataStore.h"
#include "MetaData/GeneratedStructs/EntityMetaDataGeneratedStructs.h"
#include "MetaData/MeshComponentMetaData.h"
#include "MetaData/Record/EntityMetaDataRecord.h"
#include "Read/EntityMetaDataResolvePrivate.h"
#include "Read/EntityMetaDataResolvedEntityTreePrivate.h"
#include "Compose/EntityMetaDataPrefabLevels.h"
#include "MetaData/GeneratedStructs/EntityMetaDataGeneratedStructsInvalidation.h"
#include "MetaData/MeshComponentMetaDataMaterials.h"
#include "MetaData/MeshComponentMetaDataReaders.h"
#include "Read/EntityMetaDataNodeReadersPrivate.h"
#include "Read/EntityMetaDataReadersPrivate.h"

namespace UE::EntityMetaData
{

namespace Read
{

static void GetComposedMetaDataStructs(const Compose::Private::FPrefabInheritanceChain& InEntityChain, UEntityClassMetaData* InClassMetaData, TArray<const UScriptStruct*>& OutStructs)
{
	check(IsInGameThread());
	const FMetaDataUseScope UseScope;
	OutStructs.Reset();
	const FEntityMetaDataStore& Store = InEntityChain.GetStore();

	auto AddUnique = [&OutStructs](const UScriptStruct* Struct)
	{
		if (Struct != nullptr)
		{
			OutStructs.AddUnique(Struct);
		}
	};

	// The types of the values (FEntityMetaDataComposedRecord for a record), as FindComposedMetaData is asked for them
	if (InEntityChain.HasStoreEntity())
	{
		for (const FMetadataRef& Ref : Store.GetMetadataRefs(InEntityChain.StoreEntityId))
		{
			AddUnique(Store.GetComposedMetaDataStruct(Ref));
		}
	}

	const Compose::Private::FPrefabLevels PrefabLevels = Compose::Private::MakePrefabLevels(InEntityChain, InClassMetaData);

	for (const Compose::Private::FPrefabLevel& Level : PrefabLevels.Levels)
	{
		for (const FMetadataRef& Ref : Level.GetTemplates().GetMetadataRefs(Level.TemplateEntityId))
		{
			AddUnique(Level.GetTemplates().GetComposedMetaDataStruct(Ref));
		}
	}
}

} // namespace Read

Read::FReadResult Tests::BuildMeshMaterialsForTools(const Read::FResolvedEntityTree& InTree, Read::FResolvedEntityId InNode, UObject* InMIDOuter, TArray<TObjectPtr<UMaterialInterface>>& OutMaterials)
{
	check(IsInGameThread());
	OutMaterials.Reset();
	Read::FReadResult Result;
	Result.Status = Read::EReadStatus::Unavailable;
	// The node's chain and both reads under one use scope, as a node reader holds it
	const FMetaDataUseScope UseScope;
	Compose::Private::FPrefabInheritanceChain Chain;
	if (!Read::Private::MakeNodeChain(InTree, InNode, Chain))
	{
		return Result;
	}
	FEntityMetaDataMeshComponentMaterials Materials;
	Result = Read::ReadComponentValues(Chain, InTree.GetClassMetaData(), Materials);
	const FEntityMetaDataComposedRecord* Record = Result.HasOutput() ? Read::FindComposedRecord(Chain, InTree.GetClassMetaData()) : nullptr;
	const FSoftObjectPath MeshPath = Record != nullptr ? Read::GetMeshAssetPathFromRecord(*Record) : FSoftObjectPath();
	const UObject* MeshAsset = MeshPath.IsNull() ? nullptr : MeshPath.TryLoad();
	if (MeshAsset != nullptr)
	{
		Read::BuildMaterialInstances(Materials, *MeshAsset, InMIDOuter, OutMaterials);
	}
	return Result;
}

void Tests::GetComposedMetaDataStructs(const Read::FResolvedEntityTree& InTree, Read::FResolvedEntityId InNode, TArray<const UScriptStruct*>& OutStructs)
{
	check(IsInGameThread());
	OutStructs.Reset();
	const FMetaDataUseScope UseScope;
	Compose::Private::FPrefabInheritanceChain Chain;
	if (!Read::Private::MakeNodeChain(InTree, InNode, Chain))
	{
		return;
	}
	Read::GetComposedMetaDataStructs(Chain, InTree.GetClassMetaData(), OutStructs);
}

} // namespace UE::EntityMetaData

#endif // WITH_DEV_AUTOMATION_TESTS
