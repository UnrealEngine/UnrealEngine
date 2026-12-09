// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ReferenceViewer/SReferenceViewerFilterBar.h"

#include "ReferenceViewer/ReferenceViewerSettings.h"
#include "ReferenceViewerFilters.h"

#define LOCTEXT_NAMESPACE "ReferenceViewerFilterBar"

void SReferenceViewerFilterBar::Construct(const FArguments& InArgs, UReferenceViewerSettings* InSettings)
{
	Settings = InSettings;

	SFilterBar::Construct(InArgs);

	TSharedPtr<FFilterCategory> DefaultCategory = MakeShareable( new FFilterCategory(LOCTEXT("ReferenceViewerFiltersCategory", "Other Filters"), LOCTEXT("ReferenceViewerFiltersCategoryTooltip", "Filter nodes by all filters in this category.")) );

	AddFilter(MakeShareable(new FReferenceViewerFilter_ShowCheckedOut(DefaultCategory)));
}

void SReferenceViewerFilterBar::SaveSettings()
{
	if (UReferenceViewerSettings* RefViewerSettings = Settings.Get())
	{
		// Only save & load user filters, not autofilters
		if (!RefViewerSettings->AutoUpdateFilters())
		{
			TArray<FilterState> SaveFilters;
			for (const TSharedRef<SAssetFilter>& CurrentAssetFilter : AssetFilters)
			{
				FTopLevelAssetPath AssetFilterPath = CurrentAssetFilter->GetCustomClassFilterData()->GetClassPathName();
				SaveFilters.Add(FilterState(AssetFilterPath, CurrentAssetFilter->IsEnabled()));
			}
			RefViewerSettings->SetUserFilters(SaveFilters);

			TMap<FString, bool> CustomFilters;
			for (const TSharedRef<SFilter>& ActiveFilter : Filters)
			{
				CustomFilters.Add(ActiveFilter->GetFilterName(), ActiveFilter->IsEnabled());
			}
			RefViewerSettings->SetCustomFilters(CustomFilters);
		}
	}
}

void SReferenceViewerFilterBar::LoadSettings()
{
	if (UReferenceViewerSettings* RefViewerSettings = Settings.Get())
	{
		// Only save & load user filters, not autofilters
		if (!RefViewerSettings->AutoUpdateFilters())
		{
			TArray<FilterState> SavedFilters = RefViewerSettings->GetUserFilters();
			RemoveAllFilters();
			for (FilterState& State : SavedFilters)
			{
				if (DoesAssetTypeFilterExist(State.FilterPath))
				{
					SetAssetTypeFilterCheckState(State.FilterPath, ECheckBoxState::Checked);
					ToggleAssetTypeFilterEnabled(State.FilterPath, State.bIsEnabled);
				}
			}

			const TMap<FString, bool>& CustomFilters = RefViewerSettings->GetCustomFilters();
			for (const TPair<FString, bool>& FilterElem : CustomFilters)
			{
				TSharedRef<FFilterBase<FReferenceNodeInfo&>>* FilterRefPtr = AllFrontendFilters.FindByPredicate(
					[FilterName = FilterElem.Key](const TSharedRef<FFilterBase<FReferenceNodeInfo&>>& InFilter)
					{
						return InFilter->GetName().Equals(FilterName);
					}
				);

				if (FilterRefPtr)
				{
					TSharedRef<FFilterBase<FReferenceNodeInfo&>> FilterRef = *FilterRefPtr;
					AddFilterToBar(FilterRef);
					FilterRef->SetActive(FilterElem.Value);
				}
			}
		}
	}
}

#undef LOCTEXT_NAMESPACE
