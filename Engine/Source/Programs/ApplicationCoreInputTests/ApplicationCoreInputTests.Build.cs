// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
