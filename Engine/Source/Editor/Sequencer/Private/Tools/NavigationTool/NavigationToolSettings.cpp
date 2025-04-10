// Copyright Epic Games, Inc. All Rights Reserved.

#include "Tools/NavigationTool/NavigationToolSettings.h"
#include "ISettingsModule.h"

UNavigationToolSettings::UNavigationToolSettings()
{
	CategoryName = TEXT("Sequencer");
	SectionName = TEXT("Sequence Navigation");
}

void UNavigationToolSettings::OpenEditorSettings()
{
	if (ISettingsModule* const SettingsModule = FModuleManager::GetModulePtr<ISettingsModule>(TEXT("Settings")))
	{
		const UNavigationToolSettings* const Settings = GetDefault<UNavigationToolSettings>();
		if (ensure(IsValid(Settings)))
		{
			SettingsModule->ShowViewer(Settings->GetContainerName(), Settings->GetCategoryName(), Settings->GetSectionName());
		}
	}
}

bool UNavigationToolSettings::ShouldUseMutedHierarchy() const
{
	return bUseMutedHierarchy;
}

void UNavigationToolSettings::SetUseMutedHierarchy(const bool bInUseMutedHierarchy)
{
	bUseMutedHierarchy = bInUseMutedHierarchy;
	SaveConfig();
}

bool UNavigationToolSettings::ShouldAutoExpandToSelection() const
{
	return bAutoExpandToSelection;
}

void UNavigationToolSettings::SetAutoExpandToSelection(const bool bInAutoExpandToSelection)
{
	bAutoExpandToSelection = bInAutoExpandToSelection;
	SaveConfig();
}

bool UNavigationToolSettings::ShouldAlwaysShowLockState() const
{
	return bAlwaysShowLockState;
}

void UNavigationToolSettings::SetAlwaysShowLockState(const bool bInAlwaysShowLockState)
{
	bAlwaysShowLockState = bInAlwaysShowLockState;
	SaveConfig();
}

void UNavigationToolSettings::ToggleViewModeSupport(ENavigationToolItemViewMode& InOutViewMode, const ENavigationToolItemViewMode InFlags)
{
	if (EnumHasAnyFlags(InOutViewMode, InFlags))
	{
		EnumRemoveFlags(InOutViewMode, InFlags);
	}
	else
	{
		EnumAddFlags(InOutViewMode, InFlags);
	}
}

void UNavigationToolSettings::ToggleItemDefaultViewModeSupport(const ENavigationToolItemViewMode InFlags)
{
	ToggleViewModeSupport(ItemDefaultViewMode, InFlags);
}

void UNavigationToolSettings::ToggleItemProxyViewModeSupport(const ENavigationToolItemViewMode InFlags)
{
	ToggleViewModeSupport(ItemProxyViewMode, InFlags);
}

bool UNavigationToolSettings::ShouldUseShortNames() const
{
	return bUseShortNames;
}

void UNavigationToolSettings::SetUseShortNames(const bool bInUseShortNames)
{
	bUseShortNames = bInUseShortNames;
	SaveConfig();
}

bool UNavigationToolSettings::ShouldApplyDefaultColumnView() const
{
	return bApplyDefaultColumnView;
}

void UNavigationToolSettings::SetApplyDefaultColumnView(const bool bInApplyDefaultColumnView)
{
	bApplyDefaultColumnView = bInApplyDefaultColumnView;
	SaveConfig();
}

ENavigationToolItemViewMode UNavigationToolSettings::GetItemDefaultViewMode() const
{
	return ItemDefaultViewMode;
}

ENavigationToolItemViewMode UNavigationToolSettings::GetItemProxyViewMode() const
{
	return ItemProxyViewMode;
}

FNavigationToolColumnView* UNavigationToolSettings::FindCustomColumnView(const FName InColumnId)
{
	for (FNavigationToolColumnView& ColumnView : CustomColumnViews)
	{
		if (ColumnView.ViewName == InColumnId)
		{
			return &ColumnView;
		}
	}
	return nullptr;
}

void UNavigationToolSettings::SetBuiltInFilterEnabled(const FName InFilterName, const bool bInEnabled)
{
	if (InFilterName.IsNone())
	{
		return;
	}

	if (bInEnabled)
	{
		EnabledBuiltInFilters.Add(InFilterName);
	}
	else
	{
		EnabledBuiltInFilters.Remove(InFilterName);
	}

	SaveConfig();
}

FSequencerFilterBarConfig& UNavigationToolSettings::FindOrAddFilterBar(const FName InIdentifier, const bool bInSaveConfig)
{
	FSequencerFilterBarConfig& FilterBarSettings = NavigationToolFilterBars.FindOrAdd(InIdentifier);

	if (bInSaveConfig)
	{
		SaveConfig();
	}

	return FilterBarSettings;
}

FSequencerFilterBarConfig* UNavigationToolSettings::FindFilterBar(const FName InIdentifier)
{
	return NavigationToolFilterBars.Find(InIdentifier);
}

bool UNavigationToolSettings::RemoveFilterBar(const FName InIdentifier)
{
	const int32 RemovedCount = NavigationToolFilterBars.Remove(InIdentifier) > 0;
	SaveConfig();
	return RemovedCount > 0;
}

bool UNavigationToolSettings::ShouldAutoExpandNodesOnFilterPass() const
{
	return bAutoExpandNodesOnFilterPass;
}

void UNavigationToolSettings::SetAutoExpandNodesOnFilterPass(const bool bInIncludeParents)
{
	bAutoExpandNodesOnFilterPass = bInIncludeParents;
	SaveConfig();
}

bool UNavigationToolSettings::ShouldUseFilterSubmenusForCategories() const
{
	return bUseFilterSubmenusForCategories;
}

void UNavigationToolSettings::SetUseFilterSubmenusForCategories(const bool bInUseFilterSubmenusForCategories)
{
	bUseFilterSubmenusForCategories = bInUseFilterSubmenusForCategories;
	SaveConfig();
}

bool UNavigationToolSettings::IsFilterBarVisible() const
{
	return bFilterBarVisible;
}

void UNavigationToolSettings::SetFilterBarVisible(const bool bInVisible)
{
	bFilterBarVisible = bInVisible;
	SaveConfig();
}

EFilterBarLayout UNavigationToolSettings::GetFilterBarLayout() const
{
	return LastFilterBarLayout;
}

void UNavigationToolSettings::SetFilterBarLayout(const EFilterBarLayout InLayout)
{
	LastFilterBarLayout = InLayout;
	SaveConfig();
}

float UNavigationToolSettings::GetLastFilterBarSizeCoefficient() const
{
	return FMath::Max<float>(LastFilterBarSizeCoefficient, 0.05f);
}

void UNavigationToolSettings::SetLastFilterBarSizeCoefficient(const float bInSizeCoefficient)
{
	LastFilterBarSizeCoefficient = bInSizeCoefficient;
	SaveConfig();
}

bool UNavigationToolSettings::ShouldSyncSelectionToNavigationTool() const
{
	return bSyncSelectionToNavigationTool;
}

void UNavigationToolSettings::SetSyncSelectionToNavigationTool(const bool bInSync)
{
	bSyncSelectionToNavigationTool = bInSync;
    SaveConfig();
}

bool UNavigationToolSettings::ShouldSyncSelectionToSequencer() const
{
	return bSyncSelectionToSequencer;
}

void UNavigationToolSettings::SetSyncSelectionToSequencer(const bool bInSync, const bool bInSaveConfig)
{
	bSyncSelectionToSequencer = bInSync;
	if (bInSaveConfig)
	{
		SaveConfig();
	}
}
