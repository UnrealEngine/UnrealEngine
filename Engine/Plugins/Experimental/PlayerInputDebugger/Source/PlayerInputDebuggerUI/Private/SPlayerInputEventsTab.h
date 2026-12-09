// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "InputDebugUIExtensions.h"
#include "PlayerInputDebuggerRecords.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/Views/ITableRow.h"
#include "Widgets/Views/SListView.h"

class SBox;

/**
 * Combined Input Events tab: Slate input, focus, navigation, mouse-capture and
 * cursor events, player input events and device connection/pairing changes
 * from the attached session in a single clickable log. A filtered view of
 * FPlayerInputDebuggerModel's event log; clearing and the capture-side filter
 * checkboxes act on the model.
 */
class SPlayerInputEventsTab : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SPlayerInputEventsTab) {}
		SLATE_ARGUMENT(FInputDebugUIExtensions, Extensions)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);
	virtual ~SPlayerInputEventsTab() override;

private:
	using FRecordPtr = TSharedPtr<const FInputDebugEventRecord>;

	TSharedRef<ITableRow> OnGenerateRow(FRecordPtr Item, const TSharedRef<STableViewBase>& OwnerTable);
	void OnEventLogAppended(TArrayView<const FRecordPtr> Records);
	void OnEventLogCleared();
	bool ShouldDisplayRecord(const FInputDebugEventRecord& Record) const;
	void AppendRecords(TArrayView<const FRecordPtr> Records);
	/** Rebuilds the visible list from the model's log after a view-side filter changes. */
	void RefilterLog();
	void RebuildDetails();

	bool IsEventFilterFlagSet(uint32 Flag) const;
	void SetEventFilterFlag(uint32 Flag, bool bSet);

	FInputDebugUIExtensions Extensions;

	TArray<FRecordPtr> LogItems;
	TSharedPtr<SListView<FRecordPtr>> ListView;
	bool bAutoScroll = true;
	bool bIgnoreDebuggerUIEvents = true;

	FRecordPtr SelectedItem;
	TSharedPtr<SBox> DetailsBox;
};
