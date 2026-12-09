// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
