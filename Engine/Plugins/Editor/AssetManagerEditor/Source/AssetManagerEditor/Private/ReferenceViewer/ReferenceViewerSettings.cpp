// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ReferenceViewer/ReferenceViewerSettings.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ReferenceViewerSettings)

void UReferenceViewerSettings::SetConfigSectionKey(const FString& InConfigSectionKey)
{
	ConfigSectionKey = InConfigSectionKey;
}

void UReferenceViewerSettings::OverridePerObjectConfigSection(FString& SectionName)
{
	if (ConfigSectionKey.IsEmpty())
	{
		SectionName = GetClass()->GetPathName();
	}
	else
	{
		SectionName = ConfigSectionKey + TEXT(" ") + GetClass()->GetName();
	}
}

void UReferenceViewerSettings::SaveConfigCustom()
{
	SaveConfig(CPF_Config, nullptr, GConfig, /*bAllowCopyToDefaultObject=*/false);
}

bool UReferenceViewerSettings::IsSearchDepthLimited() const
{
	return bLimitSearchDepth;
}

bool UReferenceViewerSettings::IsShowSoftReferences() const
{
	return bIsShowSoftReferences;
}

bool UReferenceViewerSettings::IsShowHardReferences() const
{
	return bIsShowHardReferences;
}

bool UReferenceViewerSettings::IsShowFilteredPackagesOnly() const
{
	return bIsShowFilteredPackagesOnly;
}

bool UReferenceViewerSettings::IsCompactMode() const
{
	return bIsCompactMode;
}

bool UReferenceViewerSettings::IsShowExternalReferencers() const
{
	return bIsShowExternalReferencers;
}

bool UReferenceViewerSettings::IsShowDuplicates() const
{
	return bIsShowDuplicates;
}

EEditorOnlyReferenceFilterType UReferenceViewerSettings::GetEditorOnlyReferenceFilterType() const
{
	return EditorOnlyReferenceFilterType;
}

bool UReferenceViewerSettings::IsShowManagementReferences() const
{
	return bIsShowManagementReferences;
}

bool UReferenceViewerSettings::IsShowSearchableNames() const
{
	return bIsShowSearchableNames;
}

bool UReferenceViewerSettings::IsShowCodePackages() const
{
	return bIsShowCodePackages;
}

bool UReferenceViewerSettings::IsShowReferencers() const
{
	return bIsShowReferencers;
}

bool UReferenceViewerSettings::IsShowDependencies() const
{
	return bIsShowDependencies;
}

void UReferenceViewerSettings::SetSearchDepthLimitEnabled(bool bNewEnabled)
{
	bLimitSearchDepth = bNewEnabled;
	SaveConfigCustom();
}

void UReferenceViewerSettings::SetShowSoftReferencesEnabled(bool bNewEnabled)
{
	bIsShowSoftReferences = bNewEnabled;
	SaveConfigCustom();
}

void UReferenceViewerSettings::SetShowHardReferencesEnabled(bool bNewEnabled)
{
	bIsShowHardReferences = bNewEnabled;
	SaveConfigCustom();
}

void UReferenceViewerSettings::SetShowFilteredPackagesOnlyEnabled(bool bNewEnabled)
{
	bIsShowFilteredPackagesOnly = bNewEnabled;
	SaveConfigCustom();
}

void UReferenceViewerSettings::SetCompactModeEnabled(bool bNewEnabled)
{
	bIsCompactMode = bNewEnabled;
	SaveConfigCustom();
}

void UReferenceViewerSettings::SetShowExternalReferencersEnabled(bool bEnabled)
{
	bIsShowExternalReferencers = bEnabled;
	SaveConfigCustom();
}

void UReferenceViewerSettings::SetShowDuplicatesEnabled(bool bNewEnabled)
{
	bIsShowDuplicates = bNewEnabled;
	SaveConfigCustom();
}

void UReferenceViewerSettings::SetEditorOnlyReferenceFilterType(EEditorOnlyReferenceFilterType Value)
{
	EditorOnlyReferenceFilterType = Value;
	SaveConfigCustom();
}

void UReferenceViewerSettings::SetShowManagementReferencesEnabled(bool bNewEnabled)
{
	bIsShowManagementReferences = bNewEnabled;
	SaveConfigCustom();
}

void UReferenceViewerSettings::SetShowSearchableNames(bool bNewEnabled)
{
	bIsShowSearchableNames = bNewEnabled;
	SaveConfigCustom();
}

void UReferenceViewerSettings::SetShowCodePackages(bool bNewEnabled)
{
	bIsShowCodePackages = bNewEnabled;
	SaveConfigCustom();
}

void UReferenceViewerSettings::SetShowReferencers(const bool bNewEnabled)
{
	bIsShowReferencers = bNewEnabled;
	SaveConfigCustom();
}

void UReferenceViewerSettings::SetShowDependencies(const bool bNewEnabled)
{
	bIsShowDependencies = bNewEnabled;
	SaveConfigCustom();
}

int32 UReferenceViewerSettings::GetSearchDependencyDepthLimit() const
{
	return MaxSearchDependencyDepth;
}

void UReferenceViewerSettings::SetSearchDependencyDepthLimit(int32 NewDepthLimit, bool bSaveConfig)
{
	MaxSearchDependencyDepth = FMath::Max(NewDepthLimit, 0);
	if (bSaveConfig)
	{
		SaveConfigCustom();
	}
}

int32 UReferenceViewerSettings::GetSearchReferencerDepthLimit() const
{
	return MaxSearchReferencerDepth;
}

void UReferenceViewerSettings::SetSearchReferencerDepthLimit(int32 NewDepthLimit, bool bSaveConfig)
{
	MaxSearchReferencerDepth = FMath::Max(NewDepthLimit, 0);
	if (bSaveConfig)
	{
		SaveConfigCustom();
	}
}

int32 UReferenceViewerSettings::GetSearchBreadthLimit() const
{
	return MaxSearchBreadth;
}

void UReferenceViewerSettings::SetSearchBreadthLimit(int32 NewBreadthLimit)
{
	MaxSearchBreadth = FMath::Max(NewBreadthLimit, 0);
	SaveConfigCustom();
}

bool UReferenceViewerSettings::GetEnableCollectionFilter() const
{
	return bEnableCollectionFilter;
}

void UReferenceViewerSettings::SetEnableCollectionFilter(bool bEnabled)
{
	bEnableCollectionFilter = bEnabled;
	SaveConfigCustom();
}

bool UReferenceViewerSettings::GetEnablePluginFilter() const
{
	return bEnablePluginFilter;
}

void UReferenceViewerSettings::SetEnablePluginFilter(bool bEnabled)
{
	bEnablePluginFilter = bEnabled;
	SaveConfigCustom();
}

bool UReferenceViewerSettings::IsShowPath() const
{
	return bIsShowPath;
}

void UReferenceViewerSettings::SetShowPathEnabled(bool bEnabled)
{
	bIsShowPath = bEnabled;
	SaveConfigCustom();
}

bool UReferenceViewerSettings::GetFiltersEnabled() const
{
	return bFiltersEnabled;
}

void UReferenceViewerSettings::SetFiltersEnabled(bool bNewEnabled)
{
	bFiltersEnabled = bNewEnabled;
	SaveConfigCustom();
}

bool UReferenceViewerSettings::GetFindPathEnabled() const
{
	return bFindPathEnabled;
}

void UReferenceViewerSettings::SetFindPathEnabled(bool bNewEnabled)
{
	bFindPathEnabled = bNewEnabled;
	SaveConfigCustom();
}

bool UReferenceViewerSettings::AutoUpdateFilters() const
{
	return bAutoUpdateFilters;
}

void UReferenceViewerSettings::SetAutoUpdateFilters(bool bEnabled)
{
	bAutoUpdateFilters = bEnabled;
	SaveConfigCustom();
}

const TArray<FilterState>& UReferenceViewerSettings::GetUserFilters() const
{
	return UserFilters;	
}

void UReferenceViewerSettings::SetUserFilters(TArray<FilterState>& InFilters)
{
	UserFilters = InFilters;
	SaveConfigCustom();
}

const TMap<FString, bool>& UReferenceViewerSettings::GetCustomFilters() const
{
	return CustomFilters;
}

void UReferenceViewerSettings::SetCustomFilters(const TMap<FString, bool>& InCustomFilters)
{
	CustomFilters = InCustomFilters;
	SaveConfigCustom();
}
