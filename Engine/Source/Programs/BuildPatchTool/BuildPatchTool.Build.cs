// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;
using System.IO;

public class BuildPatchTool : ModuleRules
{
	public BuildPatchTool(ReadOnlyTargetRules Target) : base(Target)
	{
		PrivateDependencyModuleNames.Add("MainLoop");
		PublicIncludePaths.Add("Runtime/Launch/Public");

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"BuildSettings",
				"Core",
				"CoreUObject",
				"BuildPatchServices",
				"Projects",
				"Networking",
				"HTTP",
			}
		);

		if (Target.bForceDisableAutomationTests == false && Target.Configuration != UnrealTargetConfiguration.Shipping)
		{
			PrivateDependencyModuleNames.AddRange(
				new string[]
				{
					"ApplicationCore",
					"AutomationController",
					"AutomationWorker",
					"GoogleTest",
					"Messaging",
				}
			);
		}
		else
		{
			PublicDefinitions.Add("WITH_GOOGLE_MOCK=0");
			PublicDefinitions.Add("WITH_GOOGLE_TEST=0");
		}
		PublicDefinitions.Add("WITH_ONLINEMCP=0");
	}
}
