// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class WidgetFinderEditor : ModuleRules
{
	public WidgetFinderEditor(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PrivateDependencyModuleNames.AddRange(new[]
		{
			"Core",
			"CoreUObject",
			"Documentation",
			"Engine",
			"Slate",
			"SlateCore",
			"WidgetFinder",
			"WidgetFinderCore",
			"WorkspaceMenuStructure",
		});
	}
}
