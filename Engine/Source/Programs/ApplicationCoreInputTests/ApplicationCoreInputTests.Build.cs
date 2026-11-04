// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class ApplicationCoreInputTests : TestModuleRules
{
	static ApplicationCoreInputTests()
	{
		if (InTestMode)
		{
			TestMetadata = new Metadata();
			TestMetadata.TestName = "ApplicationCoreInput";
			TestMetadata.TestShortName = "Application Core Input";
			TestMetadata.ReportType = "testdata";
		}
	}

	public ApplicationCoreInputTests(ReadOnlyTargetRules Target) : base(Target, true)
	{
		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"ApplicationCore",
				"Core",
				"CoreUObject",
			}
		);
	}
}
