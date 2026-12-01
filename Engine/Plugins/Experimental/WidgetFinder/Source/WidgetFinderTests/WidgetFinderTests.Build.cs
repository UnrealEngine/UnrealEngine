// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class WidgetFinderTests : ModuleRules
{
	public WidgetFinderTests(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PrivateDependencyModuleNames.AddRange(new[]
		{
			"Core",
			"CoreUObject",
			"CQTest",
			"Engine",
			"InputCore",
			"Json",
			"Slate",
			"SlateCore",
			"WidgetFinder",
			// The identity tests build and compile Widget Blueprints.
			"BlueprintGraph",
			"UMG",
			"UMGEditor",
			"UnrealEd",
		});
	}
}
