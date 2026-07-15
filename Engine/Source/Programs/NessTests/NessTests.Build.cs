// Copyright Epic Games, Inc. All Rights Reserved.
using UnrealBuildTool;

public class NessTests : TestModuleRules
{
	static NessTests()
	{
		if (InTestMode)
		{
			TestMetadata = new Metadata
			{
				TestName = "Ness",
				TestShortName = "Ness",
				ReportType = "testdata"
			};

			string PlatformCompilationArgs;
			foreach (var Platform in UnrealTargetPlatform.GetValidPlatforms())
			{
				PlatformCompilationArgs = "-allmodules";
				TestMetadata.PlatformCompilationExtraArgs.Add(Platform, PlatformCompilationArgs);
			}

			TestMetadata.PlatformTags.Add(UnrealTargetPlatform.Win64, "[Ness]");
		}
	}
	public NessTests(ReadOnlyTargetRules Target) : base(Target, true)
	{
		PrivateDependencyModuleNames.AddRange(
			[
				"Core",
				"NessCore"
			]);

		if (Target.bBuildWithEditorOnlyData)
		{
			PrivateDependencyModuleNames.AddRange(["DesktopPlatform"]);
		}
	}
}
