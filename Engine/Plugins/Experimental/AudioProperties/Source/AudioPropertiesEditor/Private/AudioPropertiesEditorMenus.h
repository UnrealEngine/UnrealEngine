// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AssetDefinition.h"
#include "ContentBrowserMenuContexts.h"
#include "ToolMenu.h"
#include "ToolMenuSection.h"

namespace AudioPropertiesEditorMenus
{
	inline const FName SoundToolsSectionName = "AudioPropertiesTools";

	//Owner of every menu entry this module adds, so ShutdownModule can remove them with UnregisterOwnerByName
	inline const FName MenuOwnerName = "AudioPropertiesEditor";

	//The "Audio Properties Tools" section on the context menu of a sound asset type, same label as the property sheet asset section
	inline FToolMenuSection& FindOrAddSoundToolsSection(const UAssetDefinition& InSoundAssetDefinition)
	{
		UToolMenu* Menu = UE::ContentBrowser::ExtendToolMenu_AssetContextMenu(InSoundAssetDefinition.GetAssetClass());
		check(Menu);

		FToolMenuSection& Section = Menu->FindOrAddSection(SoundToolsSectionName);
		Section.Label = NSLOCTEXT("AudioPropertiesEditor", "AudioPropertiesToolsSection_Label", "Audio Properties Tools");

		return Section;
	}
}
