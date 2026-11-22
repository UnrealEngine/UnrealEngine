// Copyright Epic Games, Inc. All Rights Reserved.
using UnrealBuildTool;

public class CoreUObjectStepsTests : TestModuleRules
{
	static CoreUObjectStepsTests()
	{
		if (InTestMode)
		{
			TestMetadata = new Metadata
			{
				TestName = "CoreUObjectSteps",
				TestShortName = "CoreUObjectSteps",
				ReportType = "xml",
				SupportedPlatforms = {
					UnrealTargetPlatform.Win64,
					UnrealTargetPlatform.Linux,
					UnrealTargetPlatform.Mac }
			};
		}
	}

	public CoreUObjectStepsTests(ReadOnlyTargetRules Target) : base(Target, true)
	{
		PrivateDependencyModuleNames.AddRange(
			new string[] {
				"ApplicationCore",
				"Core",
				"CoreUObject",
				"EngineLoop",
			});
	}
}
