// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class AgentPluginToolset : ModuleRules
{
	public AgentPluginToolset(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"AsyncFunctionResult",
				"Core",
				"CoreUObject",
				"Slate",
				"SlateCore",
				"ToolsetRegistry",
			}
		);

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"AgentCapability",
				"ApplicationCore",
				"DesktopPlatform",
				"InputCore",
			}
		);
	}
}
