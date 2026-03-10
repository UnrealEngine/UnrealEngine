// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "GameFramework/PlayerController.h"
#include "Widgets/Input/SComboBox.h"
#include "Widgets/Layout/SWidgetSwitcher.h"
#include "Widgets/SCompoundWidget.h"

class AController;
class AGameModeBase;
class SInputDevicesTab;
class SEnhancedInputTab;
class SPlayerInputEventsTab;
class SGlobalInputInfoSection;

// Entry in the player controller dropdown.
struct FPlayerControllerEntry
{
	TWeakObjectPtr<APlayerController> PC;
	FText DisplayName;
};

// Root widget for the Player Input Debugger window.
// Contains a player controller selector and three sub-tabs.
class SPlayerInputDebugger : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SPlayerInputDebugger) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);
	virtual ~SPlayerInputDebugger();

private:
	void RefreshPlayerControllers(const bool bIsPlayEnding = false);
	void OnBeginPIE(const bool bIsSimulating);
	void OnEndPIE(const bool bIsSimulating);
	void OnGameModePostLogin(AGameModeBase* GameMode, APlayerController* NewPlayer);
	void OnGameModeLogout(AGameModeBase* GameMode, AController* Exiting);
	void OnPCSelected(TSharedPtr<FPlayerControllerEntry> Entry, ESelectInfo::Type SelectInfo);
	TSharedRef<SWidget> MakePCComboEntry(TSharedPtr<FPlayerControllerEntry> Entry);
	FText GetSelectedPCText() const;
	void SelectEntry(TSharedPtr<FPlayerControllerEntry> Entry);

	TArray<TSharedPtr<FPlayerControllerEntry>> PCEntries;
	TSharedPtr<FPlayerControllerEntry> SelectedEntry;

	TSharedPtr<SComboBox<TSharedPtr<FPlayerControllerEntry>>> PCCombo;
	TSharedPtr<SWidgetSwitcher> TabSwitcher;
	int32 ActiveTabIndex = 0;

	TSharedPtr<SPlayerInputEventsTab> PlayerInputEventsTab;
	TSharedPtr<SInputDevicesTab> DevicesTab;
	TSharedPtr<SEnhancedInputTab> EnhancedInputTab;
	TSharedPtr<SGlobalInputInfoSection> GlobalInfoSection;

	FDelegateHandle BeginPIEHandle;
	FDelegateHandle EndPIEHandle;
	FDelegateHandle PostLoginHandle;
	FDelegateHandle LogoutHandle;
};
