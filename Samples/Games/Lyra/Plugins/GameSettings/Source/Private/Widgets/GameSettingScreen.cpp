// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Widgets/GameSettingScreen.h"

#include "GameSettingCollection.h"
#include "HAL/IConsoleManager.h"
#include "Widgets/GameSettingPanel.h"
#include "Widgets/Misc/GameSettingSearchBox.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(GameSettingScreen)

class UWidget;

#define LOCTEXT_NAMESPACE "GameSetting"

static TAutoConsoleVariable<bool> CVarGameSettingsEnableSearch(
	TEXT("Lyra.GameSettings.EnableSearch"),
	true,
	TEXT("Enables search on game setting screens. When false, the optional Settings_SearchBox widget is collapsed when a screen activates and SetSearchText does nothing."),
	ECVF_Default);

void UGameSettingScreen::NativeOnInitialized()
{
	Super::NativeOnInitialized();

	if (Settings_SearchBox)
	{
		Settings_SearchBox->OnTextChanged.AddDynamic(this, &ThisClass::HandleSearchTextChanged);
		SearchBoxDefaultVisibility = Settings_SearchBox->GetVisibility();
	}
}

void UGameSettingScreen::NativeOnActivated()
{
	Super::NativeOnActivated();

	if (Settings_SearchBox)
	{
		Settings_SearchBox->SetVisibility(CVarGameSettingsEnableSearch.GetValueOnGameThread() ? SearchBoxDefaultVisibility : ESlateVisibility::Collapsed);
	}

	ChangeTracker.WatchRegistry(Registry);

	OnSettingsDirtyStateChanged(HaveSettingsBeenChanged());
}

void UGameSettingScreen::NativeOnDeactivated()
{
	Super::NativeOnDeactivated();
}

UGameSettingRegistry* UGameSettingScreen::GetOrCreateRegistry()
{
	if (Registry == nullptr)
	{
		UGameSettingRegistry* NewRegistry = this->CreateRegistry();
		NewRegistry->OnSettingChangedEvent.AddUObject(this, &ThisClass::HandleSettingChanged);

		Settings_Panel->SetRegistry(NewRegistry);

		Registry = NewRegistry;
	}

	return Registry;
}

UWidget* UGameSettingScreen::NativeGetDesiredFocusTarget() const
{
	if (UWidget* Target = BP_GetDesiredFocusTarget())
	{
		return Target;
	}

	return Settings_Panel;
}

void UGameSettingScreen::ApplyChanges()
{
	if (ChangeTracker.HaveSettingsBeenChanged())
	{
		ChangeTracker.ApplyChanges();
		ClearDirtyState();
		Registry->SaveChanges();
	}
}

void UGameSettingScreen::CancelChanges()
{
	ChangeTracker.RestoreToInitial();
	ClearDirtyState();
}

void UGameSettingScreen::ClearDirtyState()
{
	ChangeTracker.ClearDirtyState();

	OnSettingsDirtyStateChanged(false);
}

bool UGameSettingScreen::AttemptToPopNavigation()
{
	if (Settings_Panel->CanPopNavigationStack())
	{
		Settings_Panel->PopNavigationStack();
		return true;
	}

	return false;
}

UGameSettingCollection* UGameSettingScreen::GetSettingCollection(FName SettingDevName, bool& HasAnySettings)
{
	HasAnySettings = false;
	
	if (UGameSettingCollection* Collection = GetRegistry()->FindSettingByDevNameChecked<UGameSettingCollection>(SettingDevName))
	{
		TArray<UGameSetting*> InOutSettings;
		
		FGameSettingFilterState FilterState;
		Collection->GetSettingsForFilter(FilterState, InOutSettings);

		HasAnySettings = InOutSettings.Num() > 0;
		
		return Collection;
	}

	return nullptr;
}

void UGameSettingScreen::NavigateToSetting(FName SettingDevName)
{
	NavigateToSettings({SettingDevName});
}

void UGameSettingScreen::NavigateToSettings(const TArray<FName>& SettingDevNames)
{
	FGameSettingFilterState FilterState;

	for (const FName SettingDevName : SettingDevNames)
	{
		if (UGameSetting* Setting = GetRegistry()->FindSettingByDevNameChecked<UGameSetting>(SettingDevName))
		{
			FilterState.AddSettingToRootList(Setting);
		}
	}

	// Navigating ends any active search, remember where we went so clearing a future search returns here.
	NavigationFilterState = FilterState;
	if (!SearchText.IsEmpty())
	{
		SearchText.Reset();
		if (Settings_SearchBox)
		{
			// SetText doesn't broadcast OnTextChanged for programmatic changes, so this won't re-enter SetSearchText.
			Settings_SearchBox->SetText(FText::GetEmpty());
		}
	}

	Settings_Panel->SetFilterState(FilterState);
}

void UGameSettingScreen::SetSearchText(const FString& InSearchText)
{
	if (!CVarGameSettingsEnableSearch.GetValueOnGameThread())
	{
		return;
	}

	FString TrimmedSearchText = InSearchText.TrimStartAndEnd();
	if (SearchText == TrimmedSearchText)
	{
		return;
	}

	SearchText = MoveTemp(TrimmedSearchText);

	// Make sure the panel has a registry to search, even if nothing has navigated yet.
	GetOrCreateRegistry();

	if (SearchText.IsEmpty())
	{
		Settings_Panel->SetFilterState(NavigationFilterState);
	}
	else
	{
		// Search every registered setting, including those normally tucked away on nested pages.
		FGameSettingFilterState SearchFilterState;
		SearchFilterState.bIncludeNestedPages = true;
		SearchFilterState.SetSearchText(SearchText);
		Settings_Panel->SetFilterState(SearchFilterState);
	}
}

void UGameSettingScreen::HandleSearchTextChanged(const FText& InSearchText)
{
	SetSearchText(InSearchText.ToString());
}

void UGameSettingScreen::HandleSettingChanged(UGameSetting* Setting, EGameSettingChangeReason Reason)
{
	OnSettingsDirtyStateChanged(true);
}

#undef LOCTEXT_NAMESPACE
