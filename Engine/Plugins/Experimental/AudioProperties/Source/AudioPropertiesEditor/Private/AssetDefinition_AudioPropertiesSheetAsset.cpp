// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AssetDefinition_AudioPropertiesSheetAsset.h"

#include "AudioPropertiesSheetEditorToolkit.h"
#include "ContentBrowserMenuContexts.h"
#include "ToolMenus.h"
#include "ToolMenuSection.h"

#define LOCTEXT_NAMESPACE "AudioPropertiesEditor"

TConstArrayView<FAssetCategoryPath> UAssetDefinition_AudioPropertiesSheetAsset::GetAssetCategories() const
{
	static const auto Categories = 
	{
		FAssetCategoryPath(EAssetCategoryPaths::Audio, 
			LOCTEXT("AssetAudioPropertiesSheetSubMenu", "Advanced"),
			FCategoryPath(LOCTEXT("AssetAudioPropertiesSheetSubMenuSection", "Properties"), ECategoryMenuType::Section))
	};
	return Categories;
}

EAssetCommandResult UAssetDefinition_AudioPropertiesSheetAsset::OpenAssets(const FAssetOpenArgs& OpenArgs) const
{
	//One property sheet editor per sheet. The asset editor subsystem brings up the open editor of a sheet instead of calling this again
	for (UAudioPropertiesSheetAsset* Sheet : OpenArgs.LoadObjects<UAudioPropertiesSheetAsset>())
	{
		const TSharedRef<FAudioPropertiesSheetEditorToolkit> SheetEditor = MakeShared<FAudioPropertiesSheetEditorToolkit>();
		SheetEditor->InitEditor(OpenArgs.GetToolkitMode(), OpenArgs.ToolkitHost, Sheet);
	}

	return EAssetCommandResult::Handled;
}

FToolMenuSection* UAssetDefinition_AudioPropertiesSheetAsset::FindContextMenuSection(FName SectionName) const
{
	TArray<FToolMenuSection*> Sections = RebuildContextMenuSections();
	
	for (FToolMenuSection* Section : Sections)
	{
		if (Section->Name == SectionName)
		{
			return Section;
		}
	}

	return nullptr;
}

TArray<FToolMenuSection*> UAssetDefinition_AudioPropertiesSheetAsset::RebuildContextMenuSections() const
{
	TArray<FToolMenuSection*> Sections;
	
	UToolMenu* Menu = UE::ContentBrowser::ExtendToolMenu_AssetContextMenu(GetAssetClass());
	check(Menu);

	FToolMenuSection& SoundSection = Menu->FindOrAddSection("Builder");
	SoundSection.Label = LOCTEXT("AudioPropertiesSheetAssetActions_Label", "Audio Properties Tools");

	Sections.Add(&SoundSection);

	return Sections;
}

#undef LOCTEXT_NAMESPACE
