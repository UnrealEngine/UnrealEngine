// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class MarkingMenus : ModuleRules
{
	public MarkingMenus(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"CoreUObject",
				"InputCore",
				"Slate",
				"SlateCore",
				"ToolMenus",
				"DeveloperSettings",
				"ToolsetCore",
				"EditorSubsystem",
			}
		);

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"Engine",
				"ApplicationCore",
				"PropertyEditor",
				"UnrealEd",
			}
		);
	}
}
