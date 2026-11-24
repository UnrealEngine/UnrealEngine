// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;
using System.IO;

public class DisplayClusterMessageInterception : ModuleRules
{
	public DisplayClusterMessageInterception(ReadOnlyTargetRules Target) : base(Target)
	{
		PrivateIncludePathModuleNames.AddRange(
			new string[] {
				"Settings",
			});

		// Types used by the public script API (DisplayClusterMessageInterceptionSubsystem.h)
		PublicDependencyModuleNames.AddRange(
			new string[] {
				"Core",
				"CoreUObject",
				"Engine",
			});

		PrivateDependencyModuleNames.AddRange(
			new string[] {
				"DisplayCluster",
				"DisplayClusterConfiguration",
				"Messaging"
			});
		if (Target.Type == TargetType.Editor || Target.Type == TargetType.Program)
		{
			PrivateDefinitions.Add("WITH_CONCERT=1");
			PrivateDependencyModuleNames.AddRange(
				new string[] {
					"Concert",
					"ConcertSyncClient",
					"ConcertSyncCore",
					"ConcertTransport"
				});
		}
	}
}
