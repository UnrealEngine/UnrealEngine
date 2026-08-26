// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "InputDebugUIExtensions.h"
#include "PlayerInputDebuggerRecords.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/Views/ITableRow.h"
#include "Widgets/Views/SListView.h"

class IInputDebugSession;
class SBox;

/**
 * Combined Input Events tab: Slate input events, player input events and
 * device connection/pairing changes from the attached session in a single
 * clickable log.
 */
class SPlayerInputEventsTab : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SPlayerInputEventsTab) {}
		SLATE_ARGUMENT(FInputDebugUIExtensions, Extensions)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);
	virtual ~SPlayerInputEventsTab() override;

	/** Switches the data source; null detaches. Clears the log on (re)attach. */
	void SetSession(TSharedPtr<IInputDebugSession> InSession);

private:
	TSharedRef<ITableRow> OnGenerateRow(TSharedPtr<FInputDebugEventRecord> Item, const TSharedRef<STableViewBase>& OwnerTable);
	void OnEventRecords(TArrayView<const FInputDebugEventRecord> Records);
	bool ShouldDisplayRecord(const FInputDebugEventRecord& Record) const;
	void AppendRecord(const FInputDebugEventRecord& Record);
	void RebuildDetails();
	void ClearLog();

	/** Pushes the mouse-focus / zero-legacy checkbox state to the capture side. */
	void UpdateSessionEventFilter();

	FInputDebugUIExtensions Extensions;
	TSharedPtr<IInputDebugSession> Session;
	FDelegateHandle EventRecordsHandle;
	FDelegateHandle StateChangedHandle;

	TArray<TSharedPtr<FInputDebugEventRecord>> LogItems;
	TSharedPtr<SListView<TSharedPtr<FInputDebugEventRecord>>> ListView;
	bool bAutoScroll = true;
	bool bIgnoreDebuggerWindowEvents = true;
	bool bFilterZeroLegacyInputs = true;
	bool bShowSlateMouseFocusEvents = false;

	TSharedPtr<FInputDebugEventRecord> SelectedItem;
	TSharedPtr<SBox> DetailsBox;

	static constexpr int32 MaxLogEntries = 1024;
};
