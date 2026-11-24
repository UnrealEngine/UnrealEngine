// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;
using System.IO;


public class DisplayClusterMultiUser : ModuleRules
{
	public DisplayClusterMultiUser(ReadOnlyTargetRules ROTargetRules) : base(ROTargetRules)
	{
		// Types used by the public settings class (DisplayClusterMultiUserSettings.h)
		PublicDependencyModuleNames.AddRange(
			new string[] {
				"Core",
				"CoreUObject",
				"DeveloperSettings",
			});

		PrivateDependencyModuleNames.AddRange(
			new string[] {
				"ConcertSyncClient",
				"DisplayClusterConfiguration",
				"Engine",
				"MediaAssets"
			});
	}
}
