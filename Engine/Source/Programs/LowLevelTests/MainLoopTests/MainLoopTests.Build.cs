// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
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
