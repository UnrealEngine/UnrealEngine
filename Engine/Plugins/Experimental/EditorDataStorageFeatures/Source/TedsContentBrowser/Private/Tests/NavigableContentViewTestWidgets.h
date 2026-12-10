// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "ContentBrowserItemWidgets.h"
#include "DataStorage/CommonTypes.h"
#include "Internationalization/Text.h"
#include "Misc/Attribute.h"
#include "Templates/Function.h"

#include "NavigableContentViewTestWidgets.generated.h"

/** Marks the rows of the tests of SNavigableContentView, which the test constructors below match */
USTRUCT(meta = (DisplayName = "Navigable Content View Test"))
struct FNavigableContentViewTestTag final : public FEditorDataStorageTag
{
	GENERATED_BODY()
};

/**
 * A dummy tag which no row has, for the Name column of the views of the tests. It only gives the column a TEDS column type:
 * FNavigableContentViewTestNameCellWidgetConstructor, registered for it, makes the cells, the sort and the search
 */
USTRUCT(meta = (DisplayName = "Name"))
struct FNavigableContentViewTestNameColumnDummyTag final : public FEditorDataStorageTag
{
	GENERATED_BODY()
};

/**
 * A dummy tag which no row has, for the Type column of the views of the tests. It only gives the column a TEDS column type:
 * FNavigableContentViewTestTypeCellWidgetConstructor, registered for it, makes the cells, the sort and the search
 */
USTRUCT(meta = (DisplayName = "Type"))
struct FNavigableContentViewTestTypeColumnDummyTag final : public FEditorDataStorageTag
{
	GENERATED_BODY()
};

/**
 * A dummy tag which no row has, for the Path column of the views of the tests. It only gives the column a TEDS column type:
 * FNavigableContentViewTestPathCellWidgetConstructor, registered for it, makes the cells, the sort and the search
 */
USTRUCT(meta = (DisplayName = "Path"))
struct FNavigableContentViewTestPathColumnDummyTag final : public FEditorDataStorageTag
{
	GENERATED_BODY()
};

/**
 * The cells of a column of the test rows, its sort and its search. The Name cell shows the label of the row, the Type cell "folder"
 * for a row with FFolderTag, else "item", and the Path cell the labels of the rows from below the root down to the row, each after
 * a '/'. The rows with FFolderTag sort first, by their label
 */
USTRUCT()
struct FNavigableContentViewTestCellWidgetConstructor : public FSimpleWidgetConstructor
{
	GENERATED_BODY()

public:
	/** Returns the text of a row in the column */
	using FReadCellText = TFunction<FString(const UE::Editor::DataStorage::ICoreProvider& Storage, UE::Editor::DataStorage::RowHandle Row)>;

	FNavigableContentViewTestCellWidgetConstructor();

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

	virtual TArray<TSharedPtr<const UE::Editor::DataStorage::FColumnSearcherInterface>> ConstructColumnSearchers(
		UE::Editor::DataStorage::ICoreProvider* DataStorage,
		UE::Editor::DataStorage::IUiProvider* DataStorageUi,
		const UE::Editor::DataStorage::FMetaDataView& Arguments) override;

	using FSimpleWidgetConstructor::GetQueryConditions;
	/** Returns null, because the factory of a cell matches the column tag of its column, which no row holds */
	virtual const UE::Editor::DataStorage::Queries::FConditions* GetQueryConditions(const UE::Editor::DataStorage::ICoreProvider* Storage) const override;

protected:
	FNavigableContentViewTestCellWidgetConstructor(const UScriptStruct* InTypeInfo, const UScriptStruct* InColumnType, FReadCellText InReadCellText);

	/** Returns the text of TargetRow in the column, read again each time the cell shows it */
	TAttribute<FText> MakeCellText(UE::Editor::DataStorage::ICoreProvider* DataStorage, UE::Editor::DataStorage::RowHandle TargetRow) const;

private:
	/** The column type of the column */
	const UScriptStruct* ColumnType = nullptr;

	FReadCellText ReadCellText;
};

USTRUCT()
struct FNavigableContentViewTestNameCellWidgetConstructor : public FNavigableContentViewTestCellWidgetConstructor
{
	GENERATED_BODY()

public:
	FNavigableContentViewTestNameCellWidgetConstructor();

	virtual TSharedPtr<SWidget> CreateWidget(
		UE::Editor::DataStorage::ICoreProvider* DataStorage,
		UE::Editor::DataStorage::IUiProvider* DataStorageUi,
		UE::Editor::DataStorage::RowHandle TargetRow,
		UE::Editor::DataStorage::RowHandle WidgetRow,
		const UE::Editor::DataStorage::FMetaDataView& Arguments) override;
};

USTRUCT()
struct FNavigableContentViewTestTypeCellWidgetConstructor : public FNavigableContentViewTestCellWidgetConstructor
{
	GENERATED_BODY()

public:
	FNavigableContentViewTestTypeCellWidgetConstructor();
};

USTRUCT()
struct FNavigableContentViewTestPathCellWidgetConstructor : public FNavigableContentViewTestCellWidgetConstructor
{
	GENERATED_BODY()

public:
	FNavigableContentViewTestPathCellWidgetConstructor();
};

namespace TedsContentBrowser::Tests
{
	// The relation which links each test row to its parent row
	inline const FName TestRelationName = TEXT("TedsContentBrowser.Tests.ChildOf");

	// Returns the cell purpose of the tests, a child of the General.Cell purpose, which holds the Name, the Type and the Path cells
	// of the test rows
	UE::Editor::DataStorage::IUiProvider::FPurposeID GetTestCellPurpose();

	// Registers the test cell purpose and the test constructors, for the rows with FNavigableContentViewTestTag, if they are not
	// registered yet
	void RegisterTestWidgetConstructors(UE::Editor::DataStorage::IUiProvider& StorageUi);
}
