// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

/*
 * The compose test hooks of the EntityMetaData module that read what compose decides (EntityMetaDataTestHooksPrivate.h): the archetype path
 * a removal placeholder is matched with, the inherited record an entity's own record is folded onto, and the components and operations a
 * level is read with. Compiled only with the automation tests.
 */

#if WITH_DEV_AUTOMATION_TESTS

#include "Tests/Compose/EntityMetaDataComposeTestHooks.h"
#include "EntityMetaDataTestHooksPrivate.h"

#include "Compose/EntityMetaDataComposePrivate.h"
#include "Compose/EntityMetaDataInheritanceChain.h"
#include "EntityMetaDataLog.h"
#include "EntityMetaDataStore.h"
#include "LoadingRules/EntityMetaDataHierarchyLoadingRules.h"
#include "MetaData/GeneratedStructs/EntityMetaDataGeneratedStructs.h"
#include "MetaData/Record/EntityMetaDataRecord.h"
#include "Compose/EntityMetaDataPrefabLevels.h"
#include "MetaData/GeneratedStructs/EntityMetaDataGeneratedStructsInvalidation.h"
#include "MetaData/Record/EntityMetaDataRecordFormat.h"

namespace UE::EntityMetaData
{

FSoftObjectPath Tests::Hooks::GetRemovalPlaceholderArchetypePath(const FEntityMetaDataStore& InStore, FEntityMetaDataId InOwner, const FSoftObjectPath& InPlaceholderTag, UEntityClassMetaData* InClassMetaData)
{
	if (!InStore.IsValid(InOwner))
	{
		return FSoftObjectPath();
	}
	const FMetaDataUseScope UseScope;
	const Compose::Private::FPrefabInheritanceChain Owner = Compose::Private::MakeInheritanceChain(InStore, InOwner, InClassMetaData);
	return HierarchyLoadingRules::GetInheritedChildArchetypePath(Owner, HierarchyLoadingRules::GetArchetypePathChildName(InPlaceholderTag), InClassMetaData);
}

bool Tests::Hooks::FindInheritedComponentNames(const FEntityMetaDataStore& InStore, FEntityMetaDataId InId, UEntityClassMetaData* InClassMetaData, TArray<FName>& OutNames)
{
	check(IsInGameThread());
	const FMetaDataUseScope UseScope;
	OutNames.Reset();
	const FEntityMetaDataSavedRecord* LevelRecord = InStore.IsValid(InId) ? InStore.FindMetadata<FEntityMetaDataSavedRecord>(InId) : nullptr;
	if (LevelRecord == nullptr)
	{
		return false;
	}
	// The inherited composed record and the compose mode, as Compose::Private::ComposeRecord decides them, without composing or flagging anything
	const Compose::Private::FPrefabInheritanceChain Entity = Compose::Private::MakeInheritanceChain(InStore, InId, InClassMetaData);
	const Compose::Private::FPrefabLevels Levels = Compose::Private::MakePrefabLevels(Entity, InClassMetaData);
	bool bHasBase = false;
	const FEntityMetaDataComposedRecord* Inherited = Compose::Private::SelectInheritedRecord(Levels, *LevelRecord, InClassMetaData, bHasBase);
	Compose::Private::FClassLoadResultCache ClassLoadResults;
	ClassLoadResults.ClassMetaData = InClassMetaData;
	bool bBaseUnavailable = false;
	const Compose::Private::EComposeMode Mode = bHasBase ? Compose::Private::DecideComposeMode(Entity, Levels, Inherited, ClassLoadResults, bBaseUnavailable) : Compose::Private::EComposeMode::OntoInherited;
	if (Mode == Compose::Private::EComposeMode::CannotCompose)
	{
		// Compose reads nothing of the level
		return false;
	}
	// A placeholder class (OwnAdditionsOnly) is read over nothing: no inherited name
	if (Mode == Compose::Private::EComposeMode::OntoInherited && Inherited != nullptr)
	{
		Inherited->Components.GetKeys(OutNames);
		for (const TPair<FName, FEntityMetaDataComposedComponent>& Pair : Inherited->ShadowedComponents)
		{
			OutNames.AddUnique(Pair.Key);
		}
		// A component a parent level named but could not compose is inherited too, as compose reads it (StartFromInherited)
		for (const FEntityMetaDataUncomposedComponent& Entry : Inherited->UncomposedComponents)
		{
			OutNames.AddUnique(Entry.Name);
		}
	}
	return true;
}

bool Tests::Hooks::GetLevelComponentOperations(const FEntityMetaDataStore& InStore, FEntityMetaDataId InId, UEntityClassMetaData* InClassMetaData, TMap<FName, EOverriddenPropertyOperation>& Out)
{
	const FMetaDataUseScope UseScope;
	Out.Reset();
	TArray<FName> InheritedNames;
	if (!FindInheritedComponentNames(InStore, InId, InClassMetaData, InheritedNames))
	{
		return false;
	}
	const FEntityMetaDataSavedRecord* LevelRecord = InStore.FindMetadata<FEntityMetaDataSavedRecord>(InId);
	if (LevelRecord == nullptr)
	{
		return false;
	}
	if (FString Error; !Record::DecodeLevelComponentOperations(*LevelRecord, InheritedNames, Out, &Error))
	{
		UE_LOGF(LogEntityMetaData, Warning, "The components of '%ls' are unreadable (%ls).", *InStore.GetRecord(InId).Path.ToString(), *Error);
		return false;
	}
	return true;
}

} // namespace UE::EntityMetaData

#endif // WITH_DEV_AUTOMATION_TESTS
