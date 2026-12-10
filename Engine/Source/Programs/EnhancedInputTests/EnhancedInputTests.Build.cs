// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
