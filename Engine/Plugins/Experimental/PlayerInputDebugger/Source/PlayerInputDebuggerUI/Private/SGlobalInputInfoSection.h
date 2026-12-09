// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "PlayerInputDebuggerMessages.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/Views/ITableRow.h"
#include "Widgets/Views/SListView.h"

class IInputDebugSession;

/**
 * Persistent collapsible section shown at the top of the debugger window
 * regardless of which tab is active. Displays the attached session's global
 * snapshot:
 *   • Currently focused Slate widget
 *   • Input Configuration (input mode, mouse settings, CommonUI state)
 *   • Input Component Stack
 */
class SGlobalInputInfoSection : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SGlobalInputInfoSection) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);
	virtual ~SGlobalInputInfoSection() override;

	/** Switches the data source; null detaches. */
	void SetSession(TSharedPtr<IInputDebugSession> InSession);

private:
	void OnGlobalInfoChanged();
	void RebuildStackRows();
	TSharedRef<ITableRow> OnGenerateStackRow(TSharedPtr<FInputDebugStackRow> Item, const TSharedRef<STableViewBase>& OwnerTable);

	/** Latest snapshot field, or em dash when unavailable. */
	FText GetSnapshotText(const FString FPlayerInputDebuggerGlobalSnapshot::* Field) const;

	TSharedPtr<IInputDebugSession> Session;
	FDelegateHandle GlobalInfoChangedHandle;

	// Input Component Stack section
	TArray<TSharedPtr<FInputDebugStackRow>> StackRows;
	TSharedPtr<SListView<TSharedPtr<FInputDebugStackRow>>> StackListView;
};
