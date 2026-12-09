// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "IShaderAuditExtension.h" // for FOnBuildShaderContextMenu
#include "Widgets/SCompoundWidget.h"
#include "Widgets/Views/SListView.h"

struct FShaderAuditSession;
struct FShaderFilterNode;

/**
 * Raw SHK entry list -- an spreadsheet view of all StableShaderKeyAndValue entries,
 * followed by the shaders that only the bytecode database has.
 *
 * Uses SListView for virtualized rendering (only visible rows get widgets).
 * Filtering is powered by FShaderFilterNode / BuildVisibleShaders.
 * Ctrl+C copies selected rows as comma-separated text.
 */
class SSHKEntryListWidget : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SSHKEntryListWidget) {}
		/** Aggregated extension hook used to append entries to a single shader's right-click menu. */
		SLATE_EVENT(FOnBuildShaderContextMenu, OnBuildShaderContextMenu)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

	/** Set (or change) the active session. Rebuilds the entry list. */
	void SetSession(TSharedPtr<FShaderAuditSession> InSession);

private:
	/** Rebuild VisibleEntryIndices from ActiveFilters, then refresh the list. */
	void ApplyFilters();

	/** Rebuild the filter tag pills in the tag bar. */
	void RebuildFilterTags();

	/** Called when the user presses Enter in the filter box. */
	void OnFilterCommitted(const FText& Text, ETextCommit::Type CommitType);

	/** Remove a filter by index. */
	void RemoveFilter(int32 Index);

	/** Copy selected rows to clipboard as comma-separated text. */
	void CopySelectedRows();

	/** True if at least one row is selected. */
	bool HasSelection() const;

	/** Format a single row (see VisibleEntryIndices) as a comma-separated string. */
	FString FormatRowAsCSV(int32 RowIndex) const;

	/** Unique shader ID shown by a row, or INDEX_NONE if the row is out of range. */
	int32 GetUniqueShaderId(int32 RowIndex) const;

	/** Row generator callback for SListView. */
	TSharedRef<class ITableRow> OnGenerateRow(TSharedPtr<int32> Item, const TSharedRef<class STableViewBase>& OwnerTable);

	/** Populate autocomplete suggestions for the filter text box. */
	void GetFilterSuggestions(const FString& Text, TArray<FString>& OutSuggestions);

	// --- Data ---
	TSharedPtr<FShaderAuditSession> Session;

	/** Column IDs parsed from FStableShaderKeyAndValue::HeaderLine(), then the unique shader columns. */
	TArray<FName> ColumnIds;

	/** Number of leading ColumnIds that come from FStableShaderKeyAndValue::HeaderLine(). */
	int32 NumSHKColumns = 0;

	/** All row indices, item N holds N (grown on ApplyFilters). */
	TArray<TSharedPtr<int32>> AllEntryIndices;

	/** Unique shaders without an SHK entry, in UniqueShaders order. Row NumEntries + I shows ArchiveOnlyShaderIds[I]. */
	TArray<int32> ArchiveOnlyShaderIds;

	/**
	 * Visible (filtered) rows. A row below StableShaderKeyAndValueArray.Num() is an SHK entry index,
	 * a higher row is an index into ArchiveOnlyShaderIds offset by that count.
	 */
	TArray<TSharedPtr<int32>> VisibleEntryIndices;

	/** The list view widget. */
	TSharedPtr<SListView<TSharedPtr<int32>>> ListView;

	/** Status text: "Showing X of Y entries". */
	TSharedPtr<class STextBlock> StatusText;

	// --- Filters ---
	TArray<FShaderFilterNode> ActiveFilters;
	TArray<FString> ActiveFilterStrings;
	TSharedPtr<class SWrapBox> FilterTagBox;
	TSharedPtr<class SSearchBox> HashSearchBox;

	/** Command list for keyboard shortcuts (Ctrl+C). */
	TSharedPtr<class FUICommandList> CommandList;

	/** Bound extension hook for per-shader right-click menu. May be unbound. */
	FOnBuildShaderContextMenu OnBuildShaderContextMenuHook;
};
