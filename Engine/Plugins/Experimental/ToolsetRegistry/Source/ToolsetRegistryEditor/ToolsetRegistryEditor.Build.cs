// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class ToolsetRegistryEditor : ModuleRules
{
	public ToolsetRegistryEditor(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;
		IWYUSupport = IWYUSupport.Full;
		bUseUnity = true;


		PublicDefinitions.Add("WITH_AIASSISTANT_EPIC_INTERNAL=1");

		PrivateDefinitions.Add(Target.Configuration == UnrealTargetConfiguration.Shipping ? "WITH_TOOLSET_SEED_AUTOCREATE=0" : "WITH_TOOLSET_SEED_AUTOCREATE=1");


		PrivateIncludePaths.Add(System.IO.Path.Combine(ModuleDirectory, "Private"));

		// Cross-module access to core's private headers + test fixtures, so editor-side
		// production code and tests can include "ToolsetRegistry/Foo.h" and "Tests/Bar.h"
		// without forcing those headers into the public API surface.
		PrivateIncludePaths.Add(System.IO.Path.Combine(ModuleDirectory, "..", "ToolsetRegistry", "Private"));


		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"ToolsetRegistry",
				"AsyncFunctionResult",
			}
			);


		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"AssetRegistry",
				"AssetTools",
				"ClassViewer",
				"ContentBrowserData",
				"CoreUObject",
				"DataValidation",
				"DeveloperSettings",
				"EditorFramework",
				"EditorScriptingUtilities",
				"EditorSubsystem",
				"Engine",
				"FileSandboxCore",
				"InterchangeEngine",
				"Json",
				"JsonUtilities",
				"JsonUtilitiesEditor",
				"Kismet",
				"BlueprintGraph",
				"Projects",
				"PropertyEditor",
				"PythonScriptPlugin",
				"SourceControl",
				"ToolsetCore",
				"ToolsetRegistryEngine",
				"UnrealEd",
			}
			);
	}
}
