// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "InputDebugUIExtensions.h"
#include "PlayerInputDebuggerRecords.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/Views/ITableRow.h"
#include "Widgets/Views/SListView.h"

class IInputDebugSession;
class SBox;
class SEditableTextBox;

// A single row in the Enhanced Input display: a context header, an IMC mode info row, or an action mapping row.
struct FEnhancedInputDisplayItem
{
	bool bIsHeader = false;
	bool bIsInputModeInfo = false;

	// Header fields
	FText ContextName;
	int32 Priority = 0;

	// Input mode info row fields (appears once per IMC, directly after its header)
	EInputDebugMappingContextFilterOptions FilterOptions = EInputDebugMappingContextFilterOptions::UseProjectDefaultQuery;
	EInputDebugRegistrationTrackingMode RegTrackingMode = EInputDebugRegistrationTrackingMode::Untracked;
	FText ModeQueryText;
	bool bShouldApplyModeFilter = false;  // False when DoNotFilter or global filtering is disabled
	bool bPassesModeFilter = false;       // Only meaningful when bShouldApplyModeFilter is true

	// Action mapping row fields
	FText ActionName;
	FKey BoundKey;
	EInputDebugTriggerEvent TriggerEvent = EInputDebugTriggerEvent::None;
	FText ValueText;

	// Asset reference for hyperlink navigation and details panel (IMC for headers/info rows, IA for action rows).
	FSoftObjectPath AssetPath;
};

/**
 * Tab showing the attached session's active Enhanced Input mapping contexts,
 * their actions, bound keys, trigger states and values for the targeted player
 * controller. Refreshes whenever the session receives a new snapshot.
 */
class SEnhancedInputTab : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SEnhancedInputTab) {}
		SLATE_ARGUMENT(FInputDebugUIExtensions, Extensions)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);
	virtual ~SEnhancedInputTab() override;

	/** Switches the data source; null detaches. */
	void SetSession(TSharedPtr<IInputDebugSession> InSession);

private:
	void OnEnhancedInputChanged();
	void RebuildDisplayItems();
	TSharedRef<ITableRow> OnGenerateRow(TSharedPtr<FEnhancedInputDisplayItem> Item, const TSharedRef<STableViewBase>& OwnerTable);

	// Context filter helpers (name-based; populated from the current snapshot)
	void RemoveFilterContext(int32 Index);
	void RebuildFilterTagsWidget();
	TArray<TSharedPtr<FString>>* GetKnownContextNames();

	// Action filter helpers
	void RemoveFilterAction(int32 Index);
	void RebuildActionFilterTagsWidget();
	TArray<TSharedPtr<FString>>* GetKnownActionNames();

	// Key type filter — dropdown menu content for the Key column header
	TSharedRef<SWidget> MakeKeyFilterMenuContent();

	void RebuildDetails();

	FInputDebugUIExtensions Extensions;
	TSharedPtr<IInputDebugSession> Session;
	FDelegateHandle EnhancedInputChangedHandle;

	TArray<TSharedPtr<FEnhancedInputDisplayItem>> DisplayItems;
	TSharedPtr<SListView<TSharedPtr<FEnhancedInputDisplayItem>>> ListView;

	// Context names to show; empty/null entries are ignored.
	TArray<TSharedPtr<FString>> FilterContexts;
	TSharedPtr<SBox> FilterTagsContainer;
	TArray<TSharedPtr<FString>> KnownContextNames;

	// When true, contexts failing the current input mode gameplay tag query are hidden.
	bool bOnlyShowContextsPassingModeFilter = false;

	// Action names to show; empty/null entries are ignored.
	TArray<TSharedPtr<FString>> FilterActions;
	TSharedPtr<SBox> ActionFilterTagsContainer;
	TArray<TSharedPtr<FString>> KnownActionNames;

	// Key type visibility flags (default all visible)
	bool bShowKeyboardKeys = true;
	bool bShowGamepadKeys  = true;
	bool bShowTouchKeys    = true;

	// Mappable Key Profiles section
	TSharedPtr<SEditableTextBox> ProfileIdInput;

	// Selection and details panel
	TSharedPtr<FEnhancedInputDisplayItem> SelectedItem;
	TSharedPtr<SBox> DetailsBox;
};
