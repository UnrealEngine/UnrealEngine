// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class WidgetFinderCore : ModuleRules
{
	public WidgetFinderCore(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(new[]
		{
			"Core",
		});
	}
}
