// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class AgentPluginToolsetEditor : ModuleRules
{
	// Configures the editor module's build dependencies and include rules.
	public AgentPluginToolsetEditor(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		IWYUSupport = IWYUSupport.Full;

		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"AgentPluginToolset",
				"Core",
				"CoreUObject",
				"DeveloperSettings",
			}
		);

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"PropertyEditor",
				"Settings",
				"Slate",
				"SlateCore",
			}
		);
	}
}
