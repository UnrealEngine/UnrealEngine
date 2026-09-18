// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class AgentPluginToolsetTests : ModuleRules
{
	public AgentPluginToolsetTests(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PrivateIncludePaths.Add(System.IO.Path.Combine(GetModuleDirectory("AgentPluginToolset"), "Private"));

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"AgentPluginToolset",
				"AgentPluginToolsetEditor",
				"AsyncFunctionResult",
				"Core",
				"CoreUObject",
				"Settings",
				"Slate",
				"SlateCore",
				"ToolsetRegistry",
			}
		);
	}
}
