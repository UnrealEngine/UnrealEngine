// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "DataStorage/Handles.h"
#include "Containers/ArrayView.h"
#include "Elements/Interfaces/TypedElementDataStorageFactory.h"
#include "Misc/NotNull.h"
#include "TedsTableViewerModel.h"
#include "Templates/Function.h"
#include "UObject/Class.h"

#include "TedsTableViewerUtils.generated.h"

namespace UE::Editor::DataStorage
{
	class FMetaDataView;
	class ICoreProvider;
	class IUiProvider;

	/**
	 * Tags a table or hierarchy viewer keeps on its row UI rows while a condition holds for the row's item. 
	 * Each entry is a condition and the tags it controls.
	 * Row UI rows reference their item through  FTypedElementRowReferenceColumn, which is what the conditions are evaluated against.
	 * The viewer applies them when a row UI row is created or reused, whenever its rows change, and on RefreshConditionalUIRowTags, so
	 * callers never add or remove the tags themselves.
	 */
	class FTedsConditionalUIRowTags
	{
	public:
		// Called with the row's item (the data row it shows). True means the row UI row should have the entry's tags.
		using FCondition = TFunction<bool(const ICoreProvider& Storage, RowHandle Item)>;

		// Add an entry: Tags are kept on a row UI row while Condition is true for its item
		TEDSTABLEVIEWER_API FTedsConditionalUIRowTags& Add(TArray<const UScriptStruct*> Tags, FCondition Condition);

		bool IsEmpty() const { return Entries.IsEmpty(); }

		// Whether any entry controls the given tag
		TEDSTABLEVIEWER_API bool HasTag(const UScriptStruct* Tag) const;

		// Set or clear each entry's tags on the given row UI rows. Rows already in the right state are left alone.
		TEDSTABLEVIEWER_API void Apply(ICoreProvider& Storage, TConstArrayView<RowHandle> UIRows) const;

		// Clear every entry's tags from the given row UI rows, e.g. before they're kept around past the viewer's lifetime
		TEDSTABLEVIEWER_API void Remove(ICoreProvider& Storage, TConstArrayView<RowHandle> UIRows) const;

	private:
		struct FEntry
		{
			TArray<const UScriptStruct*> Tags;
			FCondition Condition;
		};
		TArray<FEntry> Entries;
	};
}

struct FTypedElementWidgetConstructor;
struct FSlateBrush;
class SWidget;

// Util library for functions shared by the Teds Table Viewer and the Teds Outliner
namespace UE::Editor::DataStorage::TableViewerUtils
{
	// Delegate fired to get a custom row mapping for the table viewer
	DECLARE_DELEGATE_ThreeParams(FGetTableViewerRowMapping, const FName&, const RowHandle, FMapKey&);
	
	TEDSTABLEVIEWER_API FName GetWidgetTableName();

	// Get the name of the widget hierarchy for table viewer widgets
	// This hierarchy currently contains the relationship between the row containing the table viewer itself and individual cell widgets in that table viewer
	TEDSTABLEVIEWER_API FName GetWidgetHierarchyName();

	TEDSTABLEVIEWER_API FName GetRowWidgetTableName();

	// Gets the purpose for the table viewer row UI rows
	TEDSTABLEVIEWER_API IUiProvider::FPurposeID GetRowWidgetPurposeID();

	// Get the cell widget tag of the table viewer with the given identifier, the same tag ITableViewer::GetCellWidgetTag returns
	TEDSTABLEVIEWER_API const UScriptStruct* GetTableViewerCellWidgetTag(ICoreProvider& DataStorage, const FName& TableViewerIdentifier);
	
	// Find the longest matching common column name given a list of columns
	TEDSTABLEVIEWER_API FName FindLongestMatchingName(TConstArrayView<TWeakObjectPtr<const UScriptStruct>> ColumnTypes, int32 DefaultNameIndex);

	// Create a header widget constructor for the given columns
	TEDSTABLEVIEWER_API IUiProvider::FWidgetConstructorPtr CreateHeaderWidgetConstructor(IUiProvider& StorageUi, 
		const FMetaDataView& InMetaData, TConstArrayView<TWeakObjectPtr<const UScriptStruct>> ColumnTypes, RowHandle PurposeRow);

	// Create a copy of the provided column types array after discarding invalid entries
	TEDSTABLEVIEWER_API TArray<TWeakObjectPtr<const UScriptStruct>> CreateVerifiedColumnTypeArray(TConstArrayView<TWeakObjectPtr<const UScriptStruct>> ColumnTypes);
	
	// Scans the row for columns and tries to find the best matching icon.
	TEDSTABLEVIEWER_API const FSlateBrush* GetIconForRow(ICoreProvider* DataStorage, RowHandle Row);

	// Creates the default Row Map Key for the Table Row UI Rows
	TEDSTABLEVIEWER_API void CreateRowMappingKey(const FName& InHierarchyIdentifier, const RowHandle InItem, FMapKey& OutMapKey);

	// Walks up the UI Widget Hierarchy until finding the row with the FTableViewerRowTag
	TEDSTABLEVIEWER_API RowHandle GetTableViewerRowUiRow(const ICoreProvider* DataStorage, const RowHandle ChildWidgetRow);

	// Walks up the UI Widget Hierarchy until finding the row with the FTableViewerTag
	TEDSTABLEVIEWER_API RowHandle GetTableViewerUiRow(const ICoreProvider* DataStorage, const RowHandle ChildWidgetRow);

	// Finds all the UI Rows for the provided TableViewer and removes the rows
	TEDSTABLEVIEWER_API void RemoveAllTableViewerUIRows(ICoreProvider* DataStorage, const RowHandle TableViewerRowHandle);

	// Finds all the UI Rows for the provided TableViewer and deactivates them (adds the FTedsTableViewerInactiveRowTag)
	// ConditionalUIRowTagsToRemove, if given, are cleared from the rows first, since a later viewer reusing them may declare different ones.
	TEDSTABLEVIEWER_API void DeactivateAllTableViewerUIRows(ICoreProvider* DataStorage, const RowHandle TableViewerRowHandle,
		const FTedsConditionalUIRowTags* ConditionalUIRowTagsToRemove = nullptr);

	// Find the row UI row a table viewer keeps for an item, using the viewer's custom row mapping if it has one. Invalid if there's none yet.
	TEDSTABLEVIEWER_API RowHandle FindTableViewerUIRow(const ICoreProvider& DataStorage, const FName& TableViewerIdentifier, RowHandle Item,
		const FGetTableViewerRowMapping& GetTableViewerRowMapping);

	// Whether the row a table viewer row UI row represents can be selected: true unless the UI row has FTedsTableViewerUnselectableRowTag
	TEDSTABLEVIEWER_API bool IsTableViewerUIRowSelectable(const ICoreProvider& DataStorage, RowHandle UIRow);

	// Initializes all rows on a TableViewer for a QueryStack, creating or reactivating a row UI row for each item and then applying ConditionalUIRowTags
	TEDSTABLEVIEWER_API void InitializeAllTableViewerUIRows(ICoreProvider* DataStorage, const TArray<TableViewerItemPtr>& Items,
		const FGetTableViewerRowMapping& GetTableViewerRowMapping, const FName& TableViewerIdentifier,
		const RowHandle TableViewerRowHandle, const bool bAddHierarchyTags = false,
		const FTedsConditionalUIRowTags* ConditionalUIRowTags = nullptr);

	// Points a reused row UI row's FTypedElementRowReferenceColumn at its current item, since UI rows can outlive the item's row handle
	// (e.g. with a custom row mapping). New row UI rows get the reference when they're created.
	TEDSTABLEVIEWER_API void UpdateTableViewerUIRowReference(ICoreProvider& DataStorage, RowHandle UIRow, RowHandle Item);

	// Set the text that row widgets in the given table viewer should highlight, e.g. the active search text.
	TEDSTABLEVIEWER_API void SetHighlightText(ICoreProvider* DataStorage, RowHandle TableViewerRow, const FText& InHighlightText);

	// Returns a TAttribute<FText> bound to FHighlightTextColumn on the table viewer row owning InWidgetRow.
	// Returns an empty FText attribute if the column is not present (safe no-op outside a table viewer).
	TEDSTABLEVIEWER_API TAttribute<FText> GetHighlightTextAttribute(TNotNull<ICoreProvider*> DataStorage, RowHandle WidgetRow);

	// Builds an SRowToolTip bound to InDataRow and assigns it to InSlateOwner via SetToolTip.
	// InParentWidgetRow parents the tooltip's widget row into the table viewer hierarchy so the tooltip can resolve the
	// owning viewer's expansion state; when left invalid the tooltip always reads as expanded.
	TEDSTABLEVIEWER_API void AssignRowToolTip(const TSharedRef<SWidget>& InSlateOwner, RowHandle InDataRow, RowHandle InParentWidgetRow = InvalidRowHandle);

	// Tags InWidgetRow with FTedsTableViewerHasTooltipTag so descendant cell factories know to suppress their own tooltips.
	TEDSTABLEVIEWER_API void MarkAsHasRowTooltip(ICoreProvider& InStorage, RowHandle InWidgetRow);

	// If InParentWidgetRow carries FTedsTableViewerHasTooltipTag, propagate it to InChildWidgetRow.
	TEDSTABLEVIEWER_API void ForwardRowTooltipTag(ICoreProvider& InStorage, RowHandle InParentWidgetRow, RowHandle InChildWidgetRow);
} // namespace UE::Editor::DataStorage::TableViewerUtils

UCLASS()
class UTedsTableViewerFactory : public UEditorDataStorageFactory
{
	GENERATED_BODY()

public:
	~UTedsTableViewerFactory() override = default;

	void RegisterQueries(UE::Editor::DataStorage::ICoreProvider& DataStorage) override;
	void RegisterTables(UE::Editor::DataStorage::ICoreProvider& DataStorage) override;
	void RegisterHierarchies(UE::Editor::DataStorage::ICoreProvider& DataStorage) override;
	void RegisterWidgetPurposes(UE::Editor::DataStorage::IUiProvider& DataStorageUi) const override;
};

