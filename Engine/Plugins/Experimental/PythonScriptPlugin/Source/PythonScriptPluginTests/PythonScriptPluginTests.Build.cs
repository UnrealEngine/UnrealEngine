// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class PythonScriptPluginTests : ModuleRules
{
	public PythonScriptPluginTests(ReadOnlyTargetRules Target) : base(Target)
	{
		PrivateIncludePaths.Add(System.IO.Path.Combine(ModuleDirectory, "Private"));

		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"CoreUObject",
			}
			);

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"AutomationController",
				"BlueprintGraph",
				"ClassViewer",
				"Engine",
				"PythonScriptPlugin",
				"UnrealEd",
			}
			);
	}
}
