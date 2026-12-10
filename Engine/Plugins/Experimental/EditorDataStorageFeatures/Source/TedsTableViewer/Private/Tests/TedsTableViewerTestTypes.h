// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "DataStorage/CommonTypes.h"
#include "Elements/Interfaces/TypedElementDataStorageUiInterface.h"

#include "TedsTableViewerTestTypes.generated.h"

/** Marks the rows of the table viewer tests */
USTRUCT(meta = (DisplayName = "Table Viewer Test"))
struct FTedsTableViewerTestTag final : public FEditorDataStorageTag
{
	GENERATED_BODY()
};

/** Gives the Name column of the tests its TEDS column type. No row has it */
USTRUCT(meta = (DisplayName = "Name"))
struct FTedsTableViewerTestNameColumnTag final : public FEditorDataStorageTag
{
	GENERATED_BODY()
};

/** Gives the Kind column of the tests its TEDS column type. No row has it */
USTRUCT(meta = (DisplayName = "Kind"))
struct FTedsTableViewerTestKindColumnTag final : public FEditorDataStorageTag
{
	GENERATED_BODY()
};

/** A cell which shows the label of its row, with one sorter by label */
USTRUCT()
struct FTedsTableViewerTestCellWidgetConstructor : public FSimpleWidgetConstructor
{
	GENERATED_BODY()

public:
	FTedsTableViewerTestCellWidgetConstructor();

	virtual TSharedPtr<SWidget> CreateWidget(
		UE::Editor::DataStorage::ICoreProvider* DataStorage,
		UE::Editor::DataStorage::IUiProvider* DataStorageUi,
		UE::Editor::DataStorage::RowHandle TargetRow,
		UE::Editor::DataStorage::RowHandle WidgetRow,
		const UE::Editor::DataStorage::FMetaDataView& Arguments) override;

	virtual TArray<TSharedPtr<const UE::Editor::DataStorage::FColumnSorterInterface>> ConstructColumnSorters(
		UE::Editor::DataStorage::ICoreProvider* DataStorage,
		UE::Editor::DataStorage::IUiProvider* DataStorageUi,
		const UE::Editor::DataStorage::FMetaDataView& Arguments) override;

	using FSimpleWidgetConstructor::GetQueryConditions;
	/** Returns null: the constructor matches the column tag of its column, which no row holds */
	virtual const UE::Editor::DataStorage::Queries::FConditions* GetQueryConditions(const UE::Editor::DataStorage::ICoreProvider* Storage) const override;

protected:
	explicit FTedsTableViewerTestCellWidgetConstructor(const UScriptStruct* InTypeInfo);
};

USTRUCT()
struct FTedsTableViewerTestKindCellWidgetConstructor : public FTedsTableViewerTestCellWidgetConstructor
{
	GENERATED_BODY()

public:
	FTedsTableViewerTestKindCellWidgetConstructor();

	/** Sorts by label length, so rows tie for a secondary sort */
	virtual TArray<TSharedPtr<const UE::Editor::DataStorage::FColumnSorterInterface>> ConstructColumnSorters(
		UE::Editor::DataStorage::ICoreProvider* DataStorage,
		UE::Editor::DataStorage::IUiProvider* DataStorageUi,
		const UE::Editor::DataStorage::FMetaDataView& Arguments) override;
};

namespace UE::Editor::DataStorage::TableViewerTests
{
	// The cell purpose of the tests, a child of General.Cell
	IUiProvider::FPurposeID GetTestCellPurpose();

	// Registers the test cell purpose and constructors once
	void RegisterTestWidgetConstructors(IUiProvider& StorageUi);
}
