// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Ticker.h"
#include "DataStorage/Handles.h"
#include "DataStorage/MapKey.h"
#include "Elements/Interfaces/TypedElementDataStorageFactory.h"
#include "Templates/PimplPtr.h"
#include "UObject/ObjectMacros.h"
#include "Verse/VersePathRegistry.h"

#include "TedsVersePathRegistryFactory.generated.h"

namespace UE::Editor::DataStorage
{
	class ICoreProvider;
	class ICompatibilityProvider;
	class IVerseAccessSpecifierProvider;
}

/**
 * Broadcast after Verse path rows have been written to TEDS and interned into VersePathMappingDomain, so subscribers may resolve a path to its row immediately.
 */
DECLARE_MULTICAST_DELEGATE(FOnVersePathRowsSynced);

UCLASS()
class UTedsVersePathRegistryFactory final
	: public UEditorDataStorageFactory
{
	GENERATED_BODY()

public:
	using ICoreProvider = UE::Editor::DataStorage::ICoreProvider;
	using TableHandle = UE::Editor::DataStorage::TableHandle;
	using RelationTypeHandle = UE::Editor::DataStorage::RelationTypeHandle;

	UTedsVersePathRegistryFactory();
	virtual ~UTedsVersePathRegistryFactory() override;

	//~ Begin UEditorDataStorageFactory
	virtual void PreRegister(ICoreProvider& DataStorage) override;
	virtual void RegisterTables(ICoreProvider& DataStorage, UE::Editor::DataStorage::ICompatibilityProvider& Compat) override;
	virtual void RegisterHierarchies(ICoreProvider& DataStorage) override;
	virtual void RegisterQueries(ICoreProvider& DataStorage) override;
	virtual void PostRegister(ICoreProvider& DataStorage) override;
	virtual void PreShutdown(ICoreProvider& DataStorage) override;
	//~ End UEditorDataStorageFactory

	UE::Editor::DataStorage::IVerseAccessSpecifierProvider& GetAccessProvider() const;

	FOnVersePathRowsSynced& OnVersePathRowsSynced() { return VersePathRowsSyncedEvent; }

	// Public so the sync specs can build their own writer over a fake registry. The factory still owns the only production one.
	class FWriterImpl;

private:
	class FAccessProviderImpl;

	TPimplPtr<FAccessProviderImpl> AccessProvider;
	TPimplPtr<FWriterImpl> Writer;

	TableHandle VersePathTable = UE::Editor::DataStorage::InvalidTableHandle;
	TableHandle VersePathDomainTable = UE::Editor::DataStorage::InvalidTableHandle;
	TableHandle VersePathModuleTable = UE::Editor::DataStorage::InvalidTableHandle;
	TableHandle VersePathClassTable = UE::Editor::DataStorage::InvalidTableHandle;
	TableHandle VersePathInterfaceTable = UE::Editor::DataStorage::InvalidTableHandle;
	TableHandle VersePathFunctionTable = UE::Editor::DataStorage::InvalidTableHandle;
	TableHandle VersePathFieldTable = UE::Editor::DataStorage::InvalidTableHandle;
	TableHandle VersePathAliasTable = UE::Editor::DataStorage::InvalidTableHandle;

	RelationTypeHandle VersePathChildOfRelation = UE::Editor::DataStorage::InvalidRelationTypeHandle;
	RelationTypeHandle VersePathSubClassRelation = UE::Editor::DataStorage::InvalidRelationTypeHandle;
	RelationTypeHandle VersePathImplementsRelation = UE::Editor::DataStorage::InvalidRelationTypeHandle;
	RelationTypeHandle VersePathGrantsReadAccessRelation = UE::Editor::DataStorage::InvalidRelationTypeHandle;
	RelationTypeHandle VersePathGrantsWriteAccessRelation = UE::Editor::DataStorage::InvalidRelationTypeHandle;
	RelationTypeHandle VersePathGrantsConstructionAccessRelation = UE::Editor::DataStorage::InvalidRelationTypeHandle;
	RelationTypeHandle VersePathTypeInfoOfRelation = UE::Editor::DataStorage::InvalidRelationTypeHandle;

	FTSTicker::FDelegateHandle InitialSyncTickerHandle;

	// Handle for the OnRegistryUpdated delegate bound in PostRegister. Cleared in PreShutdown.
	FDelegateHandle VprUpdatedHandle;

	// Broadcast after each write of Verse path rows into TEDS. See OnVersePathRowsSynced().
	FOnVersePathRowsSynced VersePathRowsSyncedEvent;

	// Set in PreRegister, cleared in PreShutdown.
	ICoreProvider* DataStorage = nullptr;
};
