// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class LiveDebugViewMcp : ModuleRules
{
	public LiveDebugViewMcp(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"CoreUObject",
				"Engine",
				"Json",
				"JsonUtilities",
				"LiveDebugViewCore",
				"ModelContextProtocol",
				"Slate",
				"SlateCore"
			}
		);
	}
}
