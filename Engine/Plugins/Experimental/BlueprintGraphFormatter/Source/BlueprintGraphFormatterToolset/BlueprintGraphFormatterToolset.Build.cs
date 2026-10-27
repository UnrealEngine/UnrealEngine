// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class BlueprintGraphFormatterToolset : ModuleRules
{
	public BlueprintGraphFormatterToolset(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"BlueprintGraph",
				"BlueprintGraphFormatter",
				"Core",
				"CoreUObject",
				"Engine",
				"Kismet",
				"ToolsetRegistry",
				"UnrealEd",
			}
		);
	}
}
