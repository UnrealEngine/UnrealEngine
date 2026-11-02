// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class AgentCapabilityTests : ModuleRules
{
	public AgentCapabilityTests(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"AgentCapability",
				"Core",
			}
		);
	}
}
