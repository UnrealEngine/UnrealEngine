// Copyright Epic Games, Inc. All Rights Reserved.

namespace UnrealBuildTool.Rules
{
	public class MaterialValidation : ModuleRules
	{
		public MaterialValidation(ReadOnlyTargetRules Target) : base(Target)
		{
			AutoRTFM.DefaultMode = AutoRTFMMode.Enabled; // This module subscribes to FCoreUObjectDelegates::OnObjectModified, which can be broadcast inside an AutoRTFM transaction.

			PrivateDependencyModuleNames.AddRange(new string[] {
				"AssetDefinition",
				"ContentBrowser",
				"ToolMenus",
				"Core",
				"CoreUObject",
				"DataValidation",
				"DeveloperSettings",
				"Engine",
				"Projects",
				"PropertyEditor",
				"InputCore",
				"MaterialEditor",
				"RHI",
				"Slate",
				"SlateCore",
				"SourceControl",
				"UnrealEd",
				"BlueprintGraph",
				"Renderer",
			});
		}
	}
}