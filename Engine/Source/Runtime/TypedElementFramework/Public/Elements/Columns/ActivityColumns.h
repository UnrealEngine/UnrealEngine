// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "DataStorage/CommonTypes.h"
#include "UObject/ObjectMacros.h"

#include "ActivityColumns.generated.h"

/**
 * How far along a piece of ongoing work is. Optional, as not all work knows its size up front. Rows in the activity tables describe
 * their work with a label column.
 */
USTRUCT(meta = (DisplayName = "Activity progress"))
struct FEditorDataStorageActivityProgressColumn final : public FEditorDataStorageColumn
{
	GENERATED_BODY()

	UPROPERTY(meta = (Sortable))
	int32 Completed = 0;

	UPROPERTY(meta = (Sortable))
	int32 Total = 0;
};

namespace UE::Editor::DataStorage
{
	using FActivityProgressColumn = FEditorDataStorageActivityProgressColumn;

	/**
	 * Holds a row for every piece of work that's still ongoing, such as work spread over several frames. A row is added when the work
	 * starts and removed when it's done. Tools that only want to show part of the work derive a table from this one and read from it.
	 */
	inline const FName ActivityTableName("Editor_ActivityTable");
	/** Derived from the activity table, holding the ongoing work that debug tooling reports on. */
	inline const FName DebugActivityTableName("Editor_DebugActivityTable");
} // namespace UE::Editor::DataStorage
