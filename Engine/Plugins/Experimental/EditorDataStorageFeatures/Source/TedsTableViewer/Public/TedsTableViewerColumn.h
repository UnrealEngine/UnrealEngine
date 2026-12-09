// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "DataStorage/Handles.h"
#include "Elements/Framework/TypedElementMetaData.h"
#include "Fonts/SlateFontInfo.h"
#include "Elements/Framework/TypedElementQueryBuilder.h"
#include "Elements/Interfaces/TypedElementDataStorageUiInterface.h"
#include "Templates/SharedPointer.h"
#include "UObject/NameTypes.h"
#include "Widgets/Views/SHeaderRow.h"

struct FTypedElementWidgetConstructor;
class SWidget;

namespace UE::Editor::DataStorage
{
	class ICompatibilityProvider;
	class IUiProvider;
	class ICoreProvider;

	// Set via FColumnMetaData::AddImmutableData(IsReadOnlyExemptName, true) to keep a column's cell interactable in a read-only table viewer
	inline static const FName IsReadOnlyExemptName("IsReadOnlyExempt");

	// Set via FColumnMetaData::AddImmutableData(ColumnFixedWidthName, Width) with a double, in slate units, to give a column a fixed
	// width instead of an equal fill share. Wins over an FHeaderWidgetSizeColumn on the column's widget factories.
	inline static const FName ColumnFixedWidthName("ColumnFixedWidth");

	// Set via FColumnMetaData::AddImmutableData(ColumnCanBeHiddenName, false) to keep a column visible
	UE_INTERNAL inline static const FName ColumnCanBeHiddenName("bCanBeHidden");

	// Forces columns to report non-editable when read-only, otherwise a no-op
	class FForceReadOnlyMetaDataView final : public FMetaDataView
	{
	public:
		~FForceReadOnlyMetaDataView() override = default;

		TEDSTABLEVIEWER_API explicit FForceReadOnlyMetaDataView(bool bInIsReadOnly);
		TEDSTABLEVIEWER_API FMetaDataEntryView FindGeneric(FName AttributeName) const override;
		TEDSTABLEVIEWER_API FMetaDataEntryView FindForColumn(
			TWeakObjectPtr<const UScriptStruct> Column, FName AttributeName) const override;

	private:
		bool bIsReadOnly = false;
	};

	/*
	 * Class representing a column in the UI of the table viewer. Can be constructed using a NameID and a WidgetConstructor to create the actual
	 * widgets for rows (optionally supplying a header widget constructor and widget metadata to use)
	 */
	class FTedsTableViewerColumn
	{
	public:
		// Delegate to check if a row is currently visible in the owning table viewer's UI
		DECLARE_DELEGATE_RetVal_OneParam(bool, FIsRowVisible, const RowHandle);

		TEDSTABLEVIEWER_API FTedsTableViewerColumn(
			const FName& ColumnName, // The unique ID of this column
			const IUiProvider::FWidgetConstructorPtr& InCellWidgetConstructor, // The widget constructor to use for this column
			const TArray<TWeakObjectPtr<const UScriptStruct>>& InMatchedColumns = {}, // An optional list of matched Teds columns 
			const IUiProvider::FWidgetConstructorPtr& InHeaderWidgetConstructor = nullptr, // Optional constructor to use for the header widget
			const FMetaData& MetaData = FMetaData(), // Optional generic metadata to use when constructing widgets
			const TArray<TSharedPtr<FColumnMetaData>>& ColumnMetaData = {}, // Optional metadata specific to the matched columns
			const bool bInIsReadOnly = false); // When true, forces IsEditableName/IsConstName to non-editable regardless of ColumnMetaData

		TEDSTABLEVIEWER_API ~FTedsTableViewerColumn();
		
		TEDSTABLEVIEWER_API	TSharedPtr<SWidget> ConstructRowWidget(RowHandle InRowHandle, 
			TFunction<void(ICoreProvider&, const RowHandle&)> WidgetRowSetupDelegate = nullptr) const;
		
		TEDSTABLEVIEWER_API SHeaderRow::FColumn::FArguments ConstructHeaderRowColumn();

		TEDSTABLEVIEWER_API void Tick();
		
		TEDSTABLEVIEWER_API void SetIsRowVisibleDelegate(FIsRowVisible InIsRowVisibleDelegate);


		TEDSTABLEVIEWER_API FName GetColumnName() const;

		// Returns the name of this column used in the saved settings: the path of its first TEDS column type, because GetColumnName comes
		// from the translated display names. A column with no TEDS column type returns GetColumnName, which changes with the editor
		// language
		UE_INTERNAL TEDSTABLEVIEWER_API FName GetSavedName() const;

		TEDSTABLEVIEWER_API TConstArrayView<TWeakObjectPtr<const UScriptStruct>> GetMatchedColumns() const;

		TEDSTABLEVIEWER_API ICoreProvider* GetStorage() const;

		// Delegate triggered when a column is sorted.
		DECLARE_DELEGATE_FourParams(FOnSort, FName ColumnName, TSharedPtr<const FColumnSorterInterface> ColumnSorter,
			EColumnSortMode::Type Direction, EColumnSortPriority::Type Priority);
		// Delegate triggered used to determine is sorting is in progress.
		DECLARE_DELEGATE_RetVal(bool, FIsSorting);
		
		struct FSortHandler
		{
			FOnSort OnSortHandler;
			FIsSorting IsSortingHandler;
		};

		TEDSTABLEVIEWER_API void OnGetSearchStringCallback(const RowHandle& InRowHandle, TArray< FString >& OutSearchStrings);
		TEDSTABLEVIEWER_API void SetInitialSortMode(EColumnSortMode::Type InSortMode);
		TEDSTABLEVIEWER_API void SetSortDelegates(FSortHandler InSortDelegates);
		TEDSTABLEVIEWER_API bool HasSortInfo() const;
		TEDSTABLEVIEWER_API void ClearSort();
		TEDSTABLEVIEWER_API void OnSortCallback(EColumnSortPriority::Type InSortPriority, const FName& InColumnId, EColumnSortMode::Type InSortDirection);
		TEDSTABLEVIEWER_API FComboMetaDataView<FForceReadOnlyMetaDataView, FGenericMetaDataView, FColumnsMetaDataView> GetMetaData() const;

		// Updates whether this column reports non-editable regardless of its own ColumnMetaData
		TEDSTABLEVIEWER_API void SetReadOnly(bool bInIsReadOnly);

	protected:

		void RegisterQueries();
		void UnRegisterQueries();
		bool IsRowVisible(const RowHandle InRowHandle) const;
		void UpdateWidgets();
		
	private:

		EColumnSortMode::Type GetSortMode() const;
		EColumnSortPriority::Type GetSortPriority() const;
		bool IsSorting() const;
		bool IsManuallySorted() const;
		void OnHeaderSort(EColumnSortPriority::Type InSortPriority, const FName& InColumnId, EColumnSortMode::Type InSortDirection);
		EVisibility GetSortTextVisibility() const;
		FText GetSortText() const;

		/** The index into ColumnSorters of the sorter the column is sorted on, or INDEX_NONE while it isn't sorted. */
		int32 GetActiveSorterIndex() const;
		/** Bound per entry in the header tooltip's sorter list, so the entry in use is emphasized as the column is resorted. */
		FSlateFontInfo GetSorterFont(int32 SorterIndex) const;
		/** The arrow the header row shows for the column's sort direction, reused to mark the entry in the tooltip. */
		const FSlateBrush* GetSorterArrowBrush() const;
		EVisibility GetSorterArrowVisibility(int32 SorterIndex) const;

		/**
		 * The widget carrying the first tooltip found at or under Widget, or null when none of them has one. A header
		 * widget is handed over wrapped in a container and any decorators it asked for, so its tooltip is not on the
		 * widget the column holds.
		 */
		static TSharedPtr<SWidget> FindTooltipOwner(const TSharedRef<SWidget>& Widget);

		// The ID of the column
		FName ColumnName;

		// Widget Constructors
		IUiProvider::FWidgetConstructorPtr CellWidgetConstructor;
		IUiProvider::FWidgetConstructorPtr HeaderWidgetConstructor;

		// Teds Columns this widget constructor matched with
		TArray<TWeakObjectPtr<const UScriptStruct>> MatchedColumns;

		// The matched columns stored as a query condition for quick access
		Queries::FConditions MatchedColumnConditions;
		
		// The Metadata used to create widgets
		const FMetaData WidgetMetaData;
		const TArray<TSharedPtr<FColumnMetaData>> ColumnMetaData;

		// When true, GetMetaData() forces IsEditableName/IsConstName to non-editable regardless of ColumnMetaData
		bool bIsReadOnly = false;

		// TEDS Constructs
		ICoreProvider* Storage;
		IUiProvider* StorageUi;
		ICompatibilityProvider* StorageCompatibility;

		// Queries used to virtualize widgets when a column is added to/remove from a row
		TArray<QueryHandle> InternalObserverQueries;
		QueryHandle WidgetQuery;
		TMap<RowHandle, bool> RowsToUpdate;

		TArray<TSharedPtr<const FColumnSearcherInterface>> ColumnSearchers;

		// Sorting information
		TArray<TSharedPtr<const FColumnSorterInterface>> ColumnSorters;
		FSortHandler SortDelegates;
		FText SorterShortName;
		uint32 ColumnSorterIndex = 0;
		// Which sorter the column is currently sorted on. Recorded rather than derived from ColumnSorterIndex, which has already
		// moved on to the next step of the rotation by the time anything asks.
		int32 ActiveSorterIndex = INDEX_NONE;
		EColumnSortMode::Type InitialSortMode = EColumnSortMode::Ascending;
		EColumnSortPriority::Type SortPriority = EColumnSortPriority::None;
		bool bIsSorted = false;
		// The current sort was chosen by manually clicking the header
		bool bIsManuallySorted = false;
		// Whether the header can be clicked to sort, from the bAllowSorting metadata
		bool bCanManuallySort = true;
		
		// Delegate to check if a row is visible in the owning table viewer
		FIsRowVisible IsRowVisibleDelegate;
	};
} // namespace UE::Editor::DataStorage
