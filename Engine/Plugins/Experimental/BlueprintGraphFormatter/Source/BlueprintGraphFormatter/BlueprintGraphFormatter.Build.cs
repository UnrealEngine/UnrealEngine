// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class BlueprintGraphFormatter : ModuleRules
{
	public BlueprintGraphFormatter(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		// Public headers declare a UDeveloperSettings subclass and use FKey and EEdGraphPinDirection, so those modules are public too.
		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"CoreUObject",
				"DeveloperSettings",
				"Engine",
				"InputCore",
			}
		);

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"EditorFramework",
				"Slate",
				"SlateCore",
				"UnrealEd",
				"GraphEditor",
				"Kismet",
				"BlueprintGraph",
				"Projects",
			}
		);
	}
}
