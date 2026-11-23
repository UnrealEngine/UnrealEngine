// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class CSVToTelemetry : ModuleRules
{
	public CSVToTelemetry(ReadOnlyTargetRules Target) : base(Target)
	{
		PrivateDependencyModuleNames.AddRange(new string[] {
			"AnalyticsET",
			"ApplicationCore",
			"AssetRegistry",
			"BuildSettings",
			"Core",
			"CoreUObject",
			"CSVUtils",
			"MainLoop",
			"Horde",
			"HTTP",
			"Projects",
			"RSA",
			"StudioTelemetry",
			"TargetPlatform"
		});
	}
}
