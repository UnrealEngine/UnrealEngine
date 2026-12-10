// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Debug/TedsStatsFactory.h"

#include "Elements/Columns/StatColumns.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"

const FName UTedsStatsFactory::StatsTableName("Editor_StatsTable");
const FName UTedsStatsFactory::StatsHierarchyName("Editor_StatsHierarchy");
const FName UTedsStatsFactory::StatsGroupMappingDomain("StatsGroup");

void UTedsStatsFactory::RegisterTables(UE::Editor::DataStorage::ICoreProvider& DataStorage)
{
	StatsTable = DataStorage.RegisterTable<UE::Editor::DataStorage::FStatNameColumn>(StatsTableName);
}

void UTedsStatsFactory::RegisterHierarchies(UE::Editor::DataStorage::ICoreProvider& DataStorage)
{
	UE::Editor::DataStorage::FHierarchyRegistrationParams Parameters;
	Parameters.Name = StatsHierarchyName;
	// All groups share one hierarchy, so the group a statistic belongs to is data rather than a type.
	Parameters.Backend = UE::Editor::DataStorage::FHierarchyRegistrationParams::EBackend::Relations;
	StatsHierarchy = DataStorage.RegisterHierarchy(Parameters);
}

UE::Editor::DataStorage::TableHandle UTedsStatsFactory::GetStatsTable() const
{
	return StatsTable;
}

UE::Editor::DataStorage::FHierarchyHandle UTedsStatsFactory::GetStatsHierarchy() const
{
	return StatsHierarchy;
}
