// Copyright Epic Games, Inc. All Rights Reserved.
using UnrealBuildTool;

public class MainLoopTests : TestModuleRules
{
	static MainLoopTests()
	{
		if (InTestMode)
		{
			TestMetadata = new Metadata
			{
				TestName = "MainLoop",
				TestShortName = "MainLoop",
				ReportType = "xml",
				SupportedPlatforms = {
					UnrealTargetPlatform.Win64,
					UnrealTargetPlatform.Linux,
					UnrealTargetPlatform.Mac }
			};
		}
	}

	public MainLoopTests(ReadOnlyTargetRules Target) : base(Target, true)
	{
		PrivateDependencyModuleNames.AddRange(
			new string[] {
				"Core",
				"MainLoop",
			});
	}
}
