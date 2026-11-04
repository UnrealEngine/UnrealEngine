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
				"Sockets", // UE 5.9: free-port probe for -ModelContextProtocolPort=auto
				"ToolsetRegistry"
			});

		// UE 5.9: BCryptGenRandom for the bearer token, on every Microsoft platform.
		if (Target.Platform.IsInGroup(UnrealPlatformGroup.Microsoft))
		{
			PublicSystemLibraries.Add("bcrypt.lib");
		}
	}
}
