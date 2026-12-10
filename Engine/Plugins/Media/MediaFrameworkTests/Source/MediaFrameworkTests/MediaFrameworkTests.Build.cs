// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class MediaFrameworkTests : ModuleRules
{
	public MediaFrameworkTests(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"CoreUObject",
				"Engine",
				"Media",
				"MediaAssets",
				"MediaTestSupport",
				"MediaUtils",
				"RenderCore",
			});
	}
}
