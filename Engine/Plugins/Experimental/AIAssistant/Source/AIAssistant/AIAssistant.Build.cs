// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class AIAssistant : ModuleRules
{
	public AIAssistant(ReadOnlyTargetRules Target) : base(Target)
	{
		// For IWYU audits..
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs; // ..keep
		IWYUSupport = IWYUSupport.Full;  // ..keep, can be None/Minimal/Full
		bUseUnity = true; // ..toggle as needed, use false for IWYU audit


		PublicDefinitions.Add("WITH_AIASSISTANT_EPIC_INTERNAL=1"); 

		
		PublicIncludePaths.AddRange(
			new string[] {
				ModuleDirectory + "/Public",
			}
			);
				
		
		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"ToolsetRegistry",
				"ToolsetRegistryEditor",
			}
			);
			
		
		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"Projects",
				"InputCore",
				"EditorFramework",
				"UnrealEd",
				"ToolMenus",
				"CoreUObject",
				"Engine",
				"DeveloperSettings",
				"Json",
				"JsonUtilities",
				"JsonUtilitiesEditor",
				"EditorSubsystem",
				"HTTP",
				"EditorScriptingUtilities",
				"Kismet",
				"BlueprintGraph",
				"GraphEditor",
				"MaterialEditor",
				"PropertyEditor",
				"UMG",
				"UMGEditor",
				"ContentBrowser",
				// For the Content Browser drag-drop operations
				"ContentBrowserData",
				"AssetRegistry",
				"LevelEditor",
				"StatusBar",
				// For Python execution -
				"PythonScriptPlugin",
				// For Slate input -
				"Slate",
				"SlateCore",
				// For clipboard actions -
				"ApplicationCore",
				// For web browser -
				"WebBrowser",
				// For sandbox integration -
				"FileSandboxCore",
			}
			);

		PrivateIncludePathModuleNames.AddRange([
			"MainFrame", // IMainFrameModule
		]);
	}
}
