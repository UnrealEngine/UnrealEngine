// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class WidgetAnimationToolset : ModuleRules
{
	public WidgetAnimationToolset(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"CoreUObject",
				"Engine",
				"ToolsetRegistry",
				"ToolsetRegistryEditor",
				"UMG",
				"MovieScene",
			}
		);

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"UnrealEd",
				"Slate",
				"SlateCore",
				"UMGEditor",
				"Kismet",
				"BlueprintGraph",
				"MovieSceneTracks",
			}
		);
	}
}
