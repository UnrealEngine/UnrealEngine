// Copyright Epic Games, Inc. All Rights Reserved.

#include "AdvancedPreviewSceneMenus.h"

#include "AdvancedPreviewSceneCommands.h"
#include "ToolMenus.h"

#define LOCTEXT_NAMESPACE "AdvancedPreviewSceneMenus"

namespace UE::AdvancedPreviewScene::Menus
{

void ExtendAdvancedPreviewSceneSettings(FName InAssetViewerProfileSubmenuName)
{
	UToolMenu* const Submenu = UToolMenus::Get()->ExtendMenu(InAssetViewerProfileSubmenuName);
	if (!Submenu)
	{
		return;
	}

	FToolMenuSection& Section = Submenu->FindOrAddSection(
		"PreviewSceneSettings",
		LOCTEXT("PreviewProfileSceneSettingsSectionLabel", "Preview Scene Options")
	);

	Section.AddMenuEntry(
		FAdvancedPreviewSceneCommands::Get().ToggleEnvironment,
		LOCTEXT("ToggleEnvironmentLabel", "Background"),
		LOCTEXT("ToggleEnvironmentTooltip", "Set the visibility of the preview scene's background.")
	);
	Section.AddMenuEntry(
		FAdvancedPreviewSceneCommands::Get().ToggleFloor,
		LOCTEXT("ToggleFloorLabel", "Floor"),
		LOCTEXT("ToggleFloorTooltip", "Set the visibility of the preview scene's floor.")
	);
}

}

#undef LOCTEXT_NAMESPACE
