// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "SubsonicContentBrowserTab.h"

#include "AssetDefinition.h"
#include "AssetDefinitionRegistry.h"
#include "ContentBrowserModule.h"
#include "Editor.h"
#include "Filters/FilterBarConfig.h"
#include "IContentBrowserSingleton.h"
#include "Misc/AssetFilterData.h"
#include "Modules/ModuleManager.h"
#include "SubsonicEditorSubsystem.h"
#include "Widgets/Docking/SDockTab.h"


namespace UE::Subsonic::Editor::ContentBrowserTab
{
	TArray<FString> GetActionAssetTypeFilterNames()
	{
		const USubsonicEditorSubsystem* EditorSubsystem = GEditor ? GEditor->GetEditorSubsystem<USubsonicEditorSubsystem>() : nullptr;
		const UAssetDefinitionRegistry* DefinitionRegistry = UAssetDefinitionRegistry::Get();
		if (!EditorSubsystem || !DefinitionRegistry)
		{
			return { };
		}

		TArray<FString> FilterNames;
		for (const TObjectPtr<UAssetDefinition>& Definition : DefinitionRegistry->GetAllAssetDefinitions())
		{
			// An abstract class an action declares, such as USoundBase, has no filter of its own, so the filters come from
			// the definitions of the classes deriving from it, such as USoundWave and USoundCue.
			const UClass* AssetClass = Definition ? Definition->GetAssetClass().Get() : nullptr;
			if (!AssetClass || !EditorSubsystem->IsActionObjectClass(AssetClass))
			{
				continue;
			}

			for (const FAssetFilterData& Filter : Definition->GetFilters()->Filters)
			{
				FilterNames.AddUnique(Filter.Name);
			}
		}

		FilterNames.Sort();
		return FilterNames;
	}

	bool SeedFilterSettings(TMap<FName, FFilterBarSettings>& FilterBars, FName InstanceName)
	{
		if (FilterBars.Contains(InstanceName))
		{
			return false;
		}

		FFilterBarSettings& Settings = FilterBars.Add(InstanceName);
		for (const FString& FilterName : GetActionAssetTypeFilterNames())
		{
			Settings.TypeFilters.Add(FilterName, true);
		}

		// If no layout were saved, then the Content Browser would stack its filters vertically beside the assets, since it
		// creates its filter bar that way. A horizontal bar above them leaves the drawer's width to the assets.
		Settings.bIsLayoutSaved = true;
		Settings.FilterBarLayout = EFilterBarLayout::Horizontal;

		return true;
	}

	TSharedRef<SWidget> CreateContentBrowser(FName InstanceName, const TSharedRef<SDockTab>& ContainingTab)
	{
		// Loaded as the browser's filter bar loads it (FFilterBarBase::InitializeConfig), so that settings the user saved in
		// an earlier session count, and the seed doesn't overwrite them.
		UFilterBarConfig::Initialize();
		UFilterBarConfig* FilterBarConfig = UFilterBarConfig::Get();
		FilterBarConfig->LoadEditorConfig();

		// If the seed were left only on the UObject, then the filter bar would drop it, since it reloads the config as it
		// constructs. Saving puts the seed in the config that the reload reads.
		if (SeedFilterSettings(FilterBarConfig->FilterBars, InstanceName))
		{
			FilterBarConfig->SaveEditorConfig();
		}

		// If this browser could become the primary one, then Browse to Asset from any editor could sync it in place of the
		// level editor's browser or drawer, turning off the type filters that hide the asset.
		FContentBrowserConfig Config;
		Config.bCanSetAsPrimaryBrowser = false;

		// The tab docks in a narrow column, where a list fits more names than tiles. The browser saves the view type the
		// user picks under its instance name, so List applies until then.
		Config.InitialAssetViewType = EAssetViewType::List;

		IContentBrowserSingleton& ContentBrowser = FModuleManager::LoadModuleChecked<FContentBrowserModule>(TEXT("ContentBrowser")).Get();
		return ContentBrowser.CreateContentBrowser(InstanceName, ContainingTab, &Config);
	}
} // namespace UE::Subsonic::Editor::ContentBrowserTab
