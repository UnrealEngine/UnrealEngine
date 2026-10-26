// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class PluginLocalizationTools : ModuleRules
{
	public PluginLocalizationTools(ReadOnlyTargetRules Target) : base(Target)
	{
		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"CoreUObject",
				"DataValidation",
				"DeveloperSettings",
				"Engine",
				"InputCore",
				"Projects",
				"Slate",
				"SlateCore",
				"SourceControl",
				"UnrealEd",
				"WorkspaceMenuStructure",
				"UncontrolledChangelists",
				"MessageLog",
			});
	}
}
