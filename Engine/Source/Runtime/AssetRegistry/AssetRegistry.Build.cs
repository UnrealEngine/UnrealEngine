// Copyright Epic Games, Inc. All Rights Reserved.

using System.IO;
using UnrealBuildTool;

public class AssetRegistry : ModuleRules
{
	public AssetRegistry(ReadOnlyTargetRules Target) : base(Target)
	{
		PrivateDependencyModuleNames.AddRange(
			new string[] {
				"Core",
				"CoreUObject",
				"TraceLog",
				"ApplicationCore",
				"Projects",
				"TelemetryUtils",
				"PakFile"
			}
			);

		if (Target.bBuildEditor == true)
		{
			PrivateIncludePathModuleNames.Add("TargetPlatform");
			DynamicallyLoadedModuleNames.AddRange(new string[] { "DirectoryWatcher", "TargetPlatform" });

			if (Target.WithAutomationTests)
			{
				// Tests/AssetRegistryTestHelpers.h is public and includes DirectoryWatcherModule.h
				PublicIncludePathModuleNames.Add("DirectoryWatcher");
			}
			else
			{
				PrivateIncludePathModuleNames.Add("DirectoryWatcher");
			}
		}

		CppCompileWarningSettings.UnsafeTypeCastWarningLevel = WarningLevel.Error;
		PublicDebugVisualizerPaths.Add(Path.Combine(ModuleDirectory, "AssetRegistry.natvis"));
	}
}
