// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class NetworkReplicationSubsystem : ModuleRules
{
	public NetworkReplicationSubsystem(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"AsyncFunctionResult",
				"Core",
				"CoreOnline",
				"CoreUObject",
				"Engine",
				"IrisCore",
				"NetCore",
				"ToolsetCore",
				"ToolsetRegistry",
			}
			);
	}
}
