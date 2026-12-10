// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "DataStorage/Handles.h"
#include "DataStorage/CommonTypes.h"
#include "Templates/SharedPointer.h"
#include "UObject/Object.h"

#include "TypedElementTestColumns.generated.h"

USTRUCT(meta = (DisplayName = "ColumnA"))
struct FTestColumnA final : public FEditorDataStorageColumn
{
	GENERATED_BODY()
};

USTRUCT(meta = (DisplayName = "ColumnB"))
struct FTestColumnB final : public FEditorDataStorageColumn
{
	GENERATED_BODY()
};

USTRUCT(meta = (DisplayName = "ColumnC"))
struct FTestColumnC final : public FEditorDataStorageColumn
{
	GENERATED_BODY()
};

USTRUCT(meta = (DisplayName = "ColumnD"))
struct FTestColumnD final : public FEditorDataStorageColumn
{
	GENERATED_BODY()
};

USTRUCT(meta = (DisplayName = "ColumnE"))
struct FTestColumnE final : public FEditorDataStorageColumn
{
	GENERATED_BODY()
};

USTRUCT(meta = (DisplayName = "ColumnF"))
struct FTestColumnF final : public FEditorDataStorageColumn
{
	GENERATED_BODY()
};

USTRUCT(meta = (DisplayName = "ColumnG"))
struct FTestColumnG final : public FEditorDataStorageColumn
{
	GENERATED_BODY()
};

USTRUCT(meta = (DisplayName = "ColumnDynamic", EditorDataStorage_DynamicColumnTemplate))
struct FTestColumnDynamic final : public FEditorDataStorageColumn
{
	GENERATED_BODY()
};

USTRUCT(meta = (DisplayName = "ColumnDynamicData", EditorDataStorage_DynamicColumnTemplate))
struct FTestColumnDynamicData final : public FEditorDataStorageColumn
{
	GENERATED_BODY()

	UPROPERTY()
	int32 TestInt = 0;
};

USTRUCT(meta = (DisplayName = "ColumnInt"))
struct FTestColumnInt final : public FEditorDataStorageColumn
{
	GENERATED_BODY()
	
	UPROPERTY()
	int32 TestInt = 0;
};

// Deliberately identical in layout to FTestColumnInt so tests can detect a column binding
// fetching the wrong column as a deterministic wrong value rather than reading garbage.
USTRUCT(meta = (DisplayName = "ColumnInt2"))
struct FTestColumnInt2 final : public FEditorDataStorageColumn
{
	GENERATED_BODY()

	UPROPERTY()
	int32 TestInt = 0;
};

USTRUCT(meta = (DisplayName = "ColumnString"))
struct FTestColumnString final : public FEditorDataStorageColumn
{
	GENERATED_BODY()
	
	UPROPERTY()
    FString TestString;
};

/**
 * Reports its own destruction through a counter shared with the test, so a test can prove a value already resident in a
 * fragment was destroyed rather than overwritten. The count is shared rather than borrowed so a value that outlives the
 * test body, such as one a failing test never destroyed, still has somewhere valid to report to. DestructionCount is
 * deliberately not a UPROPERTY, so an instance that was zeroed but never constructed leaves it null and reports nothing.
 * The user declared destructor is what keeps the column out of the plain-old-data and no-destructor categories.
 */
USTRUCT(meta = (DisplayName = "ColumnDestructionCounter"))
struct FTestColumnDestructionCounter final : public FEditorDataStorageColumn
{
	GENERATED_BODY()

	~FTestColumnDestructionCounter()
	{
		if (DestructionCount.IsValid())
		{
			++(*DestructionCount);
		}
	}

	TSharedPtr<int32> DestructionCount;
};


USTRUCT(meta = (DisplayName = "TagA"))
struct FTestTagColumnA final : public FEditorDataStorageTag
{
	GENERATED_BODY()
};

USTRUCT(meta = (DisplayName = "TagB"))
struct FTestTagColumnB final : public FEditorDataStorageTag
{
	GENERATED_BODY()
};

USTRUCT(meta = (DisplayName = "TagC"))
struct FTestTagColumnC final : public FEditorDataStorageTag
{
	GENERATED_BODY()
};

USTRUCT(meta = (DisplayName = "TagD"))
struct FTestTagColumnD final : public FEditorDataStorageTag
{
	GENERATED_BODY()
};

USTRUCT(meta = (DisplayName = "TestReferenceColumn"))
struct FTEDSProcessorTestsReferenceColumn final : public FEditorDataStorageColumn
{
	GENERATED_BODY()

	// UPROPERTY()
	UE::Editor::DataStorage::RowHandle Reference = UE::Editor::DataStorage::InvalidRowHandle;

	bool IsReferenced = false;
};

USTRUCT(meta = (DisplayName = "TEDSProcessorTests_PrimaryTag"))
struct FTEDSProcessorTests_PrimaryTag final : public FEditorDataStorageTag
{
	GENERATED_BODY()
};

USTRUCT(meta = (DisplayName = "TEDSProcessorTestsSecondaryTag"))
struct FTEDSProcessorTests_SecondaryTag final : public FEditorDataStorageTag
{
	GENERATED_BODY()
};

USTRUCT(meta = (DisplayName = "TEDSProcessorTests_Linked"))
struct FTEDSProcessorTests_Linked final : public FEditorDataStorageTag
{
	GENERATED_BODY()
};

/** A UObject for testing TEDS. No editor system reacts to it. */
UCLASS(MinimalAPI, Transient)
class UTedsTestObject final : public UObject
{
	GENERATED_BODY()

public:
	UPROPERTY()
	int32 TestInt = 0;
};