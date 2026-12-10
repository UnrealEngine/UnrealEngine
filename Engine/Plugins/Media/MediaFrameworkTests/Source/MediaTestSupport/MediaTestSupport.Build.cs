// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class MediaTestSupport : ModuleRules
{
	public MediaTestSupport(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"CoreUObject",
				"Media",
				"MediaAssets",
				"MediaUtils",
			});
	}
}
