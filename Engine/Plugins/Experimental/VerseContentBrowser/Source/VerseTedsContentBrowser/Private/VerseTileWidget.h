// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "DataStorage/CommonTypes.h"
#include "Elements/Interfaces/TypedElementDataStorageFactory.h"
#include "Elements/Interfaces/TypedElementDataStorageUiInterface.h"
#include "Internationalization/Text.h"
#include "Misc/Attribute.h"
#include "Templates/Function.h"

#include "VerseTileWidget.generated.h"

UCLASS()
class UVerseTileWidgetFactory final : public UEditorDataStorageFactory
{
	GENERATED_BODY()

public:
	~UVerseTileWidgetFactory() override = default;

	/** Returns the cell purpose of the Verse content source, a child of the General.Cell purpose */
	static UE::Editor::DataStorage::IUiProvider::FPurposeID GetCellPurpose();

	// UEditorDataStorageFactory
	virtual void RegisterWidgetPurposes(UE::Editor::DataStorage::IUiProvider& DataStorageUi) const override;
	virtual void RegisterWidgetConstructors(
		UE::Editor::DataStorage::ICoreProvider& DataStorage,
		UE::Editor::DataStorage::IUiProvider& DataStorageUi) const override;
	// ~UEditorDataStorageFactory
};

/** The label of a Verse path row: its Verse name */
USTRUCT()
struct FVerseItemLabelWidgetConstructor : public FSimpleWidgetConstructor
{
	GENERATED_BODY()

public:
	FVerseItemLabelWidgetConstructor();
	~FVerseItemLabelWidgetConstructor() override = default;

	// FSimpleWidgetConstructor
	virtual TSharedPtr<SWidget> CreateWidget(
		UE::Editor::DataStorage::ICoreProvider* DataStorage,
		UE::Editor::DataStorage::IUiProvider* DataStorageUi,
		UE::Editor::DataStorage::RowHandle TargetRow,
		UE::Editor::DataStorage::RowHandle WidgetRow,
		const UE::Editor::DataStorage::FMetaDataView& Arguments) override;

	// ~FSimpleWidgetConstructor
};

/**
 * A dummy tag which no row has, for the Name column of the List view. It gives the column a TEDS column type, so
 * FVerseNameCellWidgetConstructor makes its cells, its sort and its search. The ToolTip metadata is the tooltip of the column header
 */
USTRUCT(meta = (DisplayName = "Name", ToolTip = "The Verse name of the item"))
struct FVerseNameColumnDummyTag final : public FEditorDataStorageTag
{
	GENERATED_BODY()
};

/**
 * The text cells of a column of the Verse content source, its sort and its search, which read the Verse data of each row. The
 * domains and the modules sort first, by their name
 */
USTRUCT()
struct FVerseCellWidgetConstructor : public FSimpleWidgetConstructor
{
	GENERATED_BODY()

public:
	/** Returns the text of a row in the column. Reads TEDS data only, as the sort calls it on worker threads */
	using FReadCellText = TFunction<FString(const UE::Editor::DataStorage::ICoreProvider& Storage, UE::Editor::DataStorage::RowHandle Row)>;

	FVerseCellWidgetConstructor();
	~FVerseCellWidgetConstructor() override = default;

	// FSimpleWidgetConstructor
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

	// ~FSimpleWidgetConstructor

protected:
	FVerseCellWidgetConstructor(const UScriptStruct* InTypeInfo, const UScriptStruct* InColumnType, FReadCellText InReadCellText);

	/** Returns the text of TargetRow in the column, read again each time the cell shows it */
	TAttribute<FText> MakeCellText(UE::Editor::DataStorage::ICoreProvider* DataStorage, UE::Editor::DataStorage::RowHandle TargetRow) const;

private:
	const UScriptStruct* ColumnType = nullptr;

	FReadCellText ReadCellText;
};

/** The Name cell of a Verse path row: its Verse name */
USTRUCT()
struct FVerseNameCellWidgetConstructor : public FVerseCellWidgetConstructor
{
	GENERATED_BODY()

public:
	FVerseNameCellWidgetConstructor();
	~FVerseNameCellWidgetConstructor() override = default;
};

USTRUCT()
struct FVerseAssetSubtitleWidgetConstructor : public FSimpleWidgetConstructor
{
	GENERATED_BODY()

public:
	FVerseAssetSubtitleWidgetConstructor();
	~FVerseAssetSubtitleWidgetConstructor() override = default;

	// FSimpleWidgetConstructor
	virtual TSharedPtr<SWidget> CreateWidget(
		UE::Editor::DataStorage::ICoreProvider* DataStorage,
		UE::Editor::DataStorage::IUiProvider* DataStorageUi,
		UE::Editor::DataStorage::RowHandle TargetRow,
		UE::Editor::DataStorage::RowHandle WidgetRow,
		const UE::Editor::DataStorage::FMetaDataView& Arguments) override;
	// ~FSimpleWidgetConstructor
};

USTRUCT()
struct FVerseAssetThumbnailWidgetConstructor : public FSimpleWidgetConstructor
{
	GENERATED_BODY()

public:
	FVerseAssetThumbnailWidgetConstructor();
	~FVerseAssetThumbnailWidgetConstructor() override = default;

	// FSimpleWidgetConstructor
	virtual TSharedPtr<SWidget> CreateWidget(
		UE::Editor::DataStorage::ICoreProvider* DataStorage,
		UE::Editor::DataStorage::IUiProvider* DataStorageUi,
		UE::Editor::DataStorage::RowHandle TargetRow,
		UE::Editor::DataStorage::RowHandle WidgetRow,
		const UE::Editor::DataStorage::FMetaDataView& Arguments) override;
	// ~FSimpleWidgetConstructor
};

USTRUCT()
struct FVerseFolderThumbnailWidgetConstructor : public FSimpleWidgetConstructor
{
	GENERATED_BODY()

public:
	FVerseFolderThumbnailWidgetConstructor();
	~FVerseFolderThumbnailWidgetConstructor() override = default;

	// FSimpleWidgetConstructor
	virtual TSharedPtr<SWidget> CreateWidget(
		UE::Editor::DataStorage::ICoreProvider* DataStorage,
		UE::Editor::DataStorage::IUiProvider* DataStorageUi,
		UE::Editor::DataStorage::RowHandle TargetRow,
		UE::Editor::DataStorage::RowHandle WidgetRow,
		const UE::Editor::DataStorage::FMetaDataView& Arguments) override;
	// ~FSimpleWidgetConstructor
};
