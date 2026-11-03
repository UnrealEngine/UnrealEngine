// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class ModelContextProtocol : ModuleRules
{
	public ModelContextProtocol(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;
		bAllowUETypesInNamespaces = true;

		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"CoreUObject",
				"Analytics",
				"AnalyticsET",
				"DeveloperSettings",
				"HTTPServer",
				"JsonUtilities",
				"Json"
			});

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"ImageWrapper",
				"Sockets", // UE59 (MCP-11): free-port probe for -ModelContextProtocolPort=auto
				"ToolsetRegistry"
			});

		// UE59 (MCP-14): BCryptGenRandom for the bearer token, on every Microsoft platform.
		if (Target.Platform.IsInGroup(UnrealPlatformGroup.Microsoft))
		{
			PublicSystemLibraries.Add("bcrypt.lib");
		}
	}
}
