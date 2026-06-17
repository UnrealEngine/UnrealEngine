// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class ToolsetRegistry : ModuleRules
{
	public ToolsetRegistry(ReadOnlyTargetRules Target) : base(Target)
	{
		// For IWYU audits..
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs; // ..keep
		IWYUSupport = IWYUSupport.Full;  // ..keep, can be None/Minimal/Full
		bUseUnity = true; // ..toggle as needed, use false for IWYU audit


		PublicDefinitions.Add("WITH_AIASSISTANT_EPIC_INTERNAL=1");


		PublicIncludePaths.AddRange(
			new string[] {
			}
			);


		PrivateIncludePaths.Add(System.IO.Path.Combine(ModuleDirectory, "Private"));


		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
			}
			);


		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"AssetRegistry",
				"CoreUObject",
				"DeveloperSettings",
				"Engine",
				"ImageCore",
				"ImageWrapper",
				"Json",
				"JsonUtilities",
				"Projects",
			}
			);

		if (Target.bBuildEditor)
		{
			PrivateDependencyModuleNames.AddRange(
				new string[]
				{
					"EditorFramework",
					"EditorScriptingUtilities",
					"EditorSubsystem",
					"FileSandboxCore",
					"JsonUtilitiesEditor",
					"Kismet",
					"PythonScriptPlugin",
					"UnrealEd",
				}
				);
		}


		DynamicallyLoadedModuleNames.AddRange(
			new string[]
			{
			}
			);
	}
}
