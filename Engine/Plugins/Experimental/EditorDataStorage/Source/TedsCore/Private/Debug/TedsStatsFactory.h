// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "DataStorage/Handles.h"
#include "Elements/Interfaces/TypedElementDataStorageFactory.h"
#include "UObject/ObjectMacros.h"

#include "TedsStatsFactory.generated.h"

/**
 * Sets up the storage that statistics are published into. Every statistic is a row in a single table, so any system can read
 * back what another system measured without the two knowing about each other. Statistics are gathered into groups by parenting
 * them under a group root in the statistics hierarchy, and a statistic parented to another statistic details the value above it.
 * Group roots are registered in the StatsGroupMappingDomain so a group can be located by name alone.
 */
UCLASS()
class UTedsStatsFactory final : public UEditorDataStorageFactory
{
	GENERATED_BODY()

public:
	/** Table holding every statistic, whichever group it belongs to. */
	static const FName StatsTableName;
	/** Hierarchy attaching a statistic to the group it belongs to, or to the statistic it details. */
	static const FName StatsHierarchyName;
	/** TEDS Mapping domain that the root of every statistics group is registered in, keyed on the group's name. */
	static const FName StatsGroupMappingDomain;

	~UTedsStatsFactory() override = default;

	void RegisterTables(UE::Editor::DataStorage::ICoreProvider& DataStorage) override;
	void RegisterHierarchies(UE::Editor::DataStorage::ICoreProvider& DataStorage) override;

	/**
	 * Both handles are available from the query registration pass onwards, as tables and hierarchies are registered for every
	 * factory before any factory registers its queries.
	 */
	UE::Editor::DataStorage::TableHandle GetStatsTable() const;
	UE::Editor::DataStorage::FHierarchyHandle GetStatsHierarchy() const;

private:
	UE::Editor::DataStorage::TableHandle StatsTable = UE::Editor::DataStorage::InvalidTableHandle;
	UE::Editor::DataStorage::FHierarchyHandle StatsHierarchy;
};
