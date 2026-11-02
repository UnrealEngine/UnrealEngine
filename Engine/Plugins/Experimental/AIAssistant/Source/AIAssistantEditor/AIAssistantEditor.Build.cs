// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class AIAssistantEditor : ModuleRules
{
	public AIAssistantEditor(ReadOnlyTargetRules Target) : base(Target)
	{
		// UE59 compat (MCP-27): headers that UE6 has in engine modules and 5.8 lacks, shipped in the plugin.
		PrivateIncludePaths.Add(System.IO.Path.Combine(ModuleDirectory, "Private", "UE59Compat"));

		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		IWYUSupport = IWYUSupport.Full;
		bUseUnity = true;

		PublicDefinitions.Add("WITH_AIASSISTANT_EPIC_INTERNAL=1");

		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"AIAssistant",
				"AsyncFunctionResult",
				"Core",
				"CoreUObject",
				"ToolsetRegistry",
			}
		);

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"ApplicationCore",
				"AssetRegistry",
				"AsyncFunctionResultEditor",
				"BlueprintGraph",
				"ContentBrowser",
				"ContentBrowserData",
				"DeveloperSettings",
				"EditorFramework",
				"EditorScriptingUtilities",
				"EditorSubsystem",
				"Engine",
				"FileSandboxCore",
				"GraphEditor",
				"HTTP",
				"InputCore",
				"Json",
				"JsonUtilities",
				"JsonUtilitiesEditor",
				"Kismet",
				"LevelEditor",
				"MaterialEditor",
				"ModelContextProtocol",
				"Projects",
				"PropertyEditor",
				"PythonScriptPlugin",
				"Slate",
				"SlateCore",
				"StatusBar",
				"ToolMenus",
				"ToolsetRegistryEditor",
				"UMG",
				"UMGEditor",
				"UnrealEd",
			}
		);

		PrivateIncludePathModuleNames.Add("MainFrame");
	}
}
