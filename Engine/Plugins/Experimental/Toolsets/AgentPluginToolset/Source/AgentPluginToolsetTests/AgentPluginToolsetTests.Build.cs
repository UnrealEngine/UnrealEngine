// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class AgentPluginToolsetTests : ModuleRules
{
	// Configures the modules and headers used by the toolset's automation tests.
	public AgentPluginToolsetTests(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"AgentPluginToolset",
				"AgentPluginToolsetEditor",
				"AsyncFunctionResult",
				"Core",
				"CoreUObject",
				"PropertyEditor",
				"Settings",
				"Slate",
				"SlateCore",
				"ToolsetRegistry",
				"UnrealEd",
			}
		);
	}
}
