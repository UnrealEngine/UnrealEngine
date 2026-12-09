// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Widgets/SWindow.h"
#include "Widgets/Views/SHeaderRow.h"
#include "Widgets/Views/SListView.h"

enum class ENiagaraMessageSeverity : uint8;
struct FCascadeConvConversionReport;

/** One material change or warning/error row in the conversion summary window. */
struct FCascadeConvWarningRow
{
	FString AssetPath;
	FString EmitterName;
	FString Message;
	ENiagaraMessageSeverity Severity;
};

/**
 * Modeless summary window listing material changes and non-verbose warnings/errors from a Cascade->Niagara (V2) batch,
 * as a flat list sorted by asset -> emitter -> message. Opened after conversion when the summary option is set.
 */
class SCascadeConvWarningsWindow : public SWindow
{
public:
	SLATE_BEGIN_ARGS(SCascadeConvWarningsWindow) {}
		SLATE_ARGUMENT(TArray<TSharedPtr<FCascadeConvWarningRow>>, Rows)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

	/** Flatten material changes and emitter warnings/errors (emitter Info + verbose excluded), sorted asset -> emitter -> message. */
	static TArray<TSharedPtr<FCascadeConvWarningRow>> BuildRows(const TArray<FCascadeConvConversionReport>& Reports);

	/** Build the rows and open the window modelessly (no-op outside a running Slate application). */
	static void Show(const TArray<FCascadeConvConversionReport>& Reports);

private:
	TSharedRef<ITableRow> OnGenerateRow(TSharedPtr<FCascadeConvWarningRow> Row, const TSharedRef<STableViewBase>& OwnerTable);

	/** Column-header sort: re-sort Rows by the clicked column and refresh the list. */
	EColumnSortMode::Type GetColumnSortMode(FName ColumnId) const;
	void OnColumnSortModeChanged(EColumnSortPriority::Type SortPriority, const FName& ColumnId, EColumnSortMode::Type NewSortMode);
	void SortRows();

	/** Copy every row (respecting the current sort) to the clipboard as tab-separated text. */
	FReply OnCopyClicked();

	/** Right-click menu with a Copy entry acting on the current selection (or all rows if nothing is selected). */
	TSharedPtr<SWidget> OnContextMenuOpening();
	void CopyRowsToClipboard(const TArray<TSharedPtr<FCascadeConvWarningRow>>& RowsToCopy) const;

	TArray<TSharedPtr<FCascadeConvWarningRow>> Rows;
	TSharedPtr<SListView<TSharedPtr<FCascadeConvWarningRow>>> ListView;
	FName SortColumnId;
	EColumnSortMode::Type SortMode = EColumnSortMode::Ascending;
};
