// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class WidgetFinderTEDS : ModuleRules
{
	public WidgetFinderTEDS(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(new[]
		{
			"Core",
		});

		PrivateDependencyModuleNames.AddRange(new[]
		{
			"CoreUObject",
			"TypedElementFramework",
			"WidgetFinderCore",
		});
	}
}
