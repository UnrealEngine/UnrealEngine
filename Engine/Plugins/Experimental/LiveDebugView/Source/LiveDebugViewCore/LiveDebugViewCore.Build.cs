// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class LiveDebugViewCore : ModuleRules
{
	public LiveDebugViewCore(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"CoreUObject",
				"Engine"
			}
		);

		// Public headers only forward-declare the JSON types.
		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"Json"
			}
		);
	}
}
