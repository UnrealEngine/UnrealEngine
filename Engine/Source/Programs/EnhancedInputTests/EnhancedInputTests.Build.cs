// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class EnhancedInputTests : TestModuleRules
{
	static EnhancedInputTests()
	{
		if (InTestMode)
		{
			TestMetadata = new Metadata();
			TestMetadata.TestName = "EnhancedInput";
			TestMetadata.TestShortName = "Enhanced Input";
			TestMetadata.ReportType = "testdata";
		}
	}

	public EnhancedInputTests(ReadOnlyTargetRules Target) : base(Target, true)
	{
		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"CoreUObject",
				"Engine",
				"EnhancedInput",
				"EnhancedInputTestSuite",
				"InputCore",
			}
		);
	}
}
