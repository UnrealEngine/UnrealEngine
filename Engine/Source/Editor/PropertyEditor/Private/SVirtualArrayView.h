// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/Set.h"
#include "Framework/Views/TableViewTypeTraits.h"
#include "IVirtualArrayDataSource.h"
#include "Templates/SharedPointer.h"
#include "UObject/NameTypes.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/Views/SListView.h"

class FReply;
class ITableRow;
class SHeaderRow;
class STableViewBase;
class SWidget;
struct FKeyEvent;

/** Row of a virtualized array view. Only an index, so a huge array costs one small allocation instead of one per row. */
struct FVirtualArrayRow
{
	int32 Index = INDEX_NONE;

	bool operator==(const FVirtualArrayRow& Other) const
	{
		return Index == Other.Index;
	}

	friend uint32 GetTypeHash(const FVirtualArrayRow& Row)
	{
		return ::GetTypeHash(Row.Index);
	}
};

template <>
struct TIsValidListItem<FVirtualArrayRow>
{
	enum
	{
		Value = true
	};
};

template <>
struct TListTypeTraits<FVirtualArrayRow>
{
public:
	typedef FVirtualArrayRow NullableType;

	using MapKeyFuncs = TDefaultMapHashableKeyFuncs<FVirtualArrayRow, TSharedRef<ITableRow>, false>;
	using MapKeyFuncsSparse = TDefaultMapHashableKeyFuncs<FVirtualArrayRow, FSparseItemInfo, false>;
	using SetKeyFuncs = DefaultKeyFuncs<FVirtualArrayRow>;

	template<typename U>
	static void AddReferencedObjects(FReferenceCollector& Collector,
		TArray<FVirtualArrayRow>& ItemsWithGeneratedWidgets,
		TSet<FVirtualArrayRow>& SelectedItems,
		TMap<const U*, FVirtualArrayRow>& WidgetToItemMap)
	{
	}

	static bool IsPtrValid(const FVirtualArrayRow& InRow)
	{
		return InRow.Index != INDEX_NONE;
	}

	static void ResetPtr(FVirtualArrayRow& InRow)
	{
		InRow.Index = INDEX_NONE;
	}

	static FVirtualArrayRow MakeNullPtr()
	{
		return FVirtualArrayRow();
	}

	static FVirtualArrayRow NullableItemTypeConvertToItemType(const FVirtualArrayRow& InRow)
	{
		return InRow;
	}

	static FString DebugDump(FVirtualArrayRow InRow)
	{
		return FString::FromInt(InRow.Index);
	}

	class SerializerType {};
};

/** Which columns the user hid in a virtualized array view, and which columns have already had their default visibility applied. */
struct FVirtualArrayColumnVisibility
{
	TArray<FName> HiddenColumnIds;
	TSet<FName> KnownColumnIds;
};

/**
 * Read-only table standing in for the elements of an array too large to build a details row per element.
 *
 * Only the rows scrolled into view build widgets, and cells read their values from the data source while painting,
 * so the cost follows the size of the panel rather than the element count. Rows can be selected and copied as CSV.
 */
class SVirtualArrayView : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SVirtualArrayView) {}
		/** Column visibility shared with other views of the same array. Null keeps it local to this view. */
		SLATE_ARGUMENT(TSharedPtr<FVirtualArrayColumnVisibility>, ColumnVisibility)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs, const TSharedRef<IVirtualArrayDataSource>& InDataSource);

	//~ Begin SWidget Interface
	virtual void Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime) override;
	//~ End SWidget Interface

private:
	void RebuildColumns();
	void RebuildRows();

	/** Width the index column needs to show the highest row index without clipping. */
	float GetIndexColumnWidth() const;

	TSharedRef<ITableRow> GenerateRow(FVirtualArrayRow InRow, const TSharedRef<STableViewBase>& InOwnerTable);
	TSharedPtr<SWidget> OpenContextMenu();
	TSharedRef<SWidget> OpenColumnMenu();
	void ToggleColumnVisibility(FName InColumnId);
	bool IsColumnVisible(FName InColumnId) const;
	void HandleHiddenColumnsChanged();
	FReply HandleListKeyDown(const FGeometry& InGeometry, const FKeyEvent& InKeyEvent);

	void ScrollToRow(int32 InRowIndex);
	void SelectAllRows();
	void CopySelectedRows(bool bInIncludeHeader) const;
	bool HasSelectedRows() const;

	/** Builds the CSV text placed on the clipboard, one line per selected row in index order. */
	FString BuildClipboardText(bool bInIncludeHeader) const;

	/** Text of a single cell, shared by the rows and the clipboard so copied values match what is shown. */
	FString GetCellCopyText(int32 InRowIndex, FName InColumnId) const;

	FText GetSummaryText() const;
	TOptional<int32> GetScrollToRowValue() const;

	TSharedPtr<IVirtualArrayDataSource> DataSource;

	/** Never null. Owned by the details view when shared, so it lives as long as the panel rather than this widget. */
	TSharedPtr<FVirtualArrayColumnVisibility> ColumnVisibility;

	/** Data source columns, in display order, preceded by the index column the view adds itself. */
	TArray<FVirtualArrayColumn> Columns;

	/** One entry per element. Only the entries scrolled into view build widgets. */
	TArray<FVirtualArrayRow> Rows;

	TSharedPtr<SListView<FVirtualArrayRow>> ListView;
	TSharedPtr<SHeaderRow> HeaderRow;

	/**
	 * Set while columns are being added to the header. Hiding a column makes the header broadcast its visibility change,
	 * and storing that mid build would record the columns that exist so far as the complete hidden set.
	 */
	bool bIsRebuildingColumns = false;

	/** Row count and columns version the view was last built from, used to follow changes made elsewhere. */
	int32 CachedNumRows = 0;
	uint32 CachedColumnsVersion = 0;

	int32 ScrollToRowIndex = 0;
};
