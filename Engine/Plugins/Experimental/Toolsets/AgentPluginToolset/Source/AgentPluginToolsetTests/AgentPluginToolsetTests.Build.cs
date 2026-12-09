// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
