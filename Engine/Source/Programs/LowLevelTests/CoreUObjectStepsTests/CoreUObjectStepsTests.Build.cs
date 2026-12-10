// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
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
				"MainLoop",
			});
	}
}
