// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class WidgetFinderToolset : ModuleRules
{
	public WidgetFinderToolset(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(new[]
		{
			"AsyncFunctionResult",
			"Core",
			"CoreUObject",
			"ToolsetRegistry",
			"WidgetFinder",
		});

		PrivateDependencyModuleNames.AddRange(new[]
		{
			"Json",
			"JsonUtilities",
			"SlateCore",
			"SlateInspectorToolset",
			"WidgetFinderCore",
		});
	}
}
