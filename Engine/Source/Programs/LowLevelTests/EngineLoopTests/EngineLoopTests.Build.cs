// Copyright Epic Games, Inc. All Rights Reserved.
using UnrealBuildTool;

public class EngineLoopTests : TestModuleRules
{
	static EngineLoopTests()
	{
		if (InTestMode)
		{
			TestMetadata = new Metadata
			{
				TestName = "EngineLoop",
				TestShortName = "EngineLoop",
				ReportType = "xml",
				SupportedPlatforms = {
					UnrealTargetPlatform.Win64,
					UnrealTargetPlatform.Linux,
					UnrealTargetPlatform.Mac }
			};
		}
	}

	public EngineLoopTests(ReadOnlyTargetRules Target) : base(Target, true)
	{
		PrivateDependencyModuleNames.AddRange(
			new string[] {
				"Core",
				"EngineLoop",
			});
	}
}
