// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "DataStorage/CommonTypes.h"
#include "Internationalization/Text.h"
#include "UObject/ObjectMacros.h"

#include "StatColumns.generated.h"

/**
 * Identifies a statistic within the group it belongs to and labels it wherever it's shown. Fixed for the lifetime of the row,
 * as it's what readers locate a statistic by while its value keeps changing.
 */
USTRUCT(meta = (DisplayName = "Statistic name"))
struct FEditorDataStorageStatNameColumn final : public FEditorDataStorageColumn
{
	GENERATED_BODY()

	UPROPERTY(meta = (Searchable, Sortable))
	FName Name;
};

/** Explains what a statistic measures, for readers that have room to show more than its name. */
USTRUCT(meta = (DisplayName = "Statistic description"))
struct FEditorDataStorageStatDescriptionColumn final : public FEditorDataStorageColumn
{
	GENERATED_BODY()

	UPROPERTY(meta = (Searchable))
	FText Description;
};

/**
 * A statistic that counts something. Wider than the counts it typically totals up, because a statistic sums a figure over
 * everything that reports it and the sum outgrows the range any single contributor needs.
 */
USTRUCT(meta = (DisplayName = "Statistic count"))
struct FEditorDataStorageStatCountColumn final : public FEditorDataStorageColumn
{
	GENERATED_BODY()

	UPROPERTY(meta = (Sortable))
	int64 Count = 0;
};

/** A statistic that measures a proportion, from 0 to 100. */
USTRUCT(meta = (DisplayName = "Statistic percentage"))
struct FEditorDataStorageStatPercentageColumn final : public FEditorDataStorageColumn
{
	GENERATED_BODY()

	UPROPERTY(meta = (Sortable))
	float Percentage = 0.0f;
};

/** A statistic that measures an amount of memory, in bytes. */
USTRUCT(meta = (DisplayName = "Statistic memory"))
struct FEditorDataStorageStatMemoryColumn final : public FEditorDataStorageColumn
{
	GENERATED_BODY()

	UPROPERTY(meta = (Sortable))
	uint64 Bytes = 0;
};

namespace UE::Editor::DataStorage
{
	using FStatNameColumn = FEditorDataStorageStatNameColumn;
	using FStatDescriptionColumn = FEditorDataStorageStatDescriptionColumn;
	using FStatCountColumn = FEditorDataStorageStatCountColumn;
	using FStatPercentageColumn = FEditorDataStorageStatPercentageColumn;
	using FStatMemoryColumn = FEditorDataStorageStatMemoryColumn;
} // namespace UE::Editor::DataStorage
