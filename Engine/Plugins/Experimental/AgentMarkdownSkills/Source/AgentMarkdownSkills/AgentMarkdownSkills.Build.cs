// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class AgentMarkdownSkills : ModuleRules
{
	public AgentMarkdownSkills(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		PublicDependencyModuleNames.AddRange(new[] { "Core" });
		PrivateDependencyModuleNames.AddRange(new[] { "AgentCapability", "CoreUObject", "ToolsetRegistry", "Projects" });
	}
}
