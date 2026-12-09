// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "TedsVersePathRegistryFactory.h"
#include "Verse/VersePathRegistry.h"

namespace UE::Editor::DataStorage
{
	class IVersePathRegistryView;
}

// Pimpl that owns the VPR -> TEDS sync (initial walk plus OnRegistryUpdated). Holds no
// ICoreProvider reference; every TEDS-manipulating method takes one as the first
// parameter so the caller controls storage lifetime and threading.
class UTedsVersePathRegistryFactory::FWriterImpl final
{
	using FPathData = UE::VersePathRegistry::FPathData;
	using FPathHandle = UE::VersePathRegistry::FPathHandle;
	using FRegistryEvents = UE::VersePathRegistry::FRegistryEvents;
	using EPathKind = UE::VersePathRegistry::EPathKind;
	using RowHandle = UE::Editor::DataStorage::RowHandle;

public:
	struct FInit
	{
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
		// Required, not owned, and must outlive the writer. Every registry read the writer makes goes through it.
		const UE::Editor::DataStorage::IVersePathRegistryView* Registry = nullptr;
	};

	explicit FWriterImpl(const FInit& Init);

	// Called by the factory at the first tick after PostRegister.
	void PerformInitialSync(ICoreProvider& Storage);

	// Called by the factory in response to FVersePathRegistry::OnRegistryUpdated.
	void OnVprAppended(ICoreProvider& Storage, const FRegistryEvents& Events);

private:
	RowHandle CreateOrGetRow(
		ICoreProvider& Storage,
		const FPathData& PathData,
		FPathHandle Handle);
	// Returns the live row already interned under VersePath, or InvalidRowHandle when there is
	// none. A mapping that outlived its row is dropped, so the caller may always intern a
	// replacement after an InvalidRowHandle result.
	RowHandle ResolveInternedRow(
		ICoreProvider& Storage,
		const FString& VersePath) const;
	// Brings a row another writer interned first (an ancestor stub, or a prefab row from
	// CreateVersePathClassRow) up to the authoritative VPR data. Last writer wins.
	void PromoteRow(
		ICoreProvider& Storage,
		RowHandle Row,
		const FPathData& PathData,
		FPathHandle Handle);
	void PopulateRowColumns(
		ICoreProvider& Storage,
		RowHandle Row,
		const FPathData& PathData,
		FPathHandle Handle);
	void RebuildRelations(
		ICoreProvider& Storage,
		RowHandle Row,
		const FPathData& PathData);
	void EnsureVersePathChildOfRelations(
		ICoreProvider& Storage,
		const TArray<TPair<RowHandle, FPathData>>& TouchedRows);
	TableHandle TableForKind(EPathKind Kind) const;

	const TableHandle VersePathTable;
	const TableHandle VersePathDomainTable;
	const TableHandle VersePathModuleTable;
	const TableHandle VersePathClassTable;
	const TableHandle VersePathInterfaceTable;
	const TableHandle VersePathFunctionTable;
	const TableHandle VersePathFieldTable;
	const TableHandle VersePathAliasTable;

	const RelationTypeHandle VersePathChildOfRelation;
	const RelationTypeHandle VersePathSubClassRelation;
	const RelationTypeHandle VersePathImplementsRelation;
	const RelationTypeHandle VersePathGrantsReadAccessRelation;
	const RelationTypeHandle VersePathGrantsWriteAccessRelation;
	const RelationTypeHandle VersePathGrantsConstructionAccessRelation;

	const UE::Editor::DataStorage::IVersePathRegistryView* const Registry;

	int32 OnVprAppendedCallCount = 0;
	int32 EnsureCreatedCount = 0;
};
