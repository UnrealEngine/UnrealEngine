// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class AssetProvenanceUI : ModuleRules
{
	public AssetProvenanceUI(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"AssetProvenance",
				"Core",
				"SlateCore",
			}
			);

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"ContentBrowser",
				"CoreUObject",
				"DesktopPlatform",
				"Engine",
				"ImageCore",
				"InputCore",
				// The details customization that picks a sensitive data storage service from the registered ones.
				"PropertyEditor",
				// ISettingsModule, so the notification about unstorable sensitive data can open the provenance settings.
				"Settings",
				"Slate",
				"ToolMenus",
				"ToolWidgets",
				"UnrealEd",
			}
			);
	}
}
