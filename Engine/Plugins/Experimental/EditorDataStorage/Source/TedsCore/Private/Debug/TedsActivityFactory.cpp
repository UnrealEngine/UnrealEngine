// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Debug/TedsActivityFactory.h"

#include "EditorDataStorageSettings.h"
#include "Elements/Columns/ActivityColumns.h"
#include "Elements/Columns/TypedElementLabelColumns.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"

void UTedsActivityFactory::RegisterTables(UE::Editor::DataStorage::ICoreProvider& DataStorage)
{
	using namespace UE::Editor::DataStorage;

	// Only a few rows are expected, so a small chunk saves memory over the default. Set on each table as a derived table doesn't take
	// it from its source.
	constexpr int32 ActivityChunkMemorySize = static_cast<int32>(EChunkMemorySize::Size4Kb);

	const TableHandle ActivityTable = DataStorage.RegisterTable<FTypedElementLabelColumn>(
		ActivityTableName, FTableRegistrationOptions{ .MemorySize = ActivityChunkMemorySize });
	DataStorage.RegisterTable<>(
		DebugActivityTableName, FTableRegistrationOptions{ .SourceTable = ActivityTable, .MemorySize = ActivityChunkMemorySize });
}
