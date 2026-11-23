// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class WidgetExecutorTests : ModuleRules
{
	public WidgetExecutorTests(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PrivateDependencyModuleNames.AddRange(new[]
		{
			"ApplicationCore",
			"AsyncFunctionResult",
			"Core",
			"CoreUObject",
			"CQTest",
			"Engine",
			"InputCore",
			"Json",
			"Slate",
			"SlateCore",
			"WidgetExecutor",
			"WidgetHelper",
		});
	}
}
