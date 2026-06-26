// Copyright Epic Games, Inc. All Rights Reserved.
using UnrealBuildTool;

public class PlainPropsTests : TestModuleRules
{
	static PlainPropsTests()
	{
		if (InTestMode)
		{
			TestMetadata = new Metadata
			{
				TestName = "PlainProps",
				TestShortName = "PlainProps",
				ReportType = "testdata"
			};

			string PlatformCompilationArgs;
			foreach (var Platform in UnrealTargetPlatform.GetValidPlatforms())
			{
				PlatformCompilationArgs = "-allmodules";
				TestMetadata.PlatformCompilationExtraArgs.Add(Platform, PlatformCompilationArgs);
			}

			TestMetadata.PlatformTags.Add(UnrealTargetPlatform.Win64, "[PlainProps]");
		}
	}
	public PlainPropsTests(ReadOnlyTargetRules Target) : base(Target, true)
	{
		PrivateDependencyModuleNames.AddRange(
			[
				"Core",
				"PlainProps"
			]);

		if (Target.bBuildWithEditorOnlyData)
		{
			PrivateDependencyModuleNames.AddRange(["DesktopPlatform"]);
		}
	}
}
