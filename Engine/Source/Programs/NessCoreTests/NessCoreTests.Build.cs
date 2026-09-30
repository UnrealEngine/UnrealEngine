// Copyright Epic Games, Inc. All Rights Reserved.
using UnrealBuildTool;

public class NessCoreTests : TestModuleRules
{
	static NessCoreTests()
	{
		if (InTestMode)
		{
			TestMetadata = new Metadata
			{
				TestName = "NessCore",
				TestShortName = "NessCore",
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
	public NessCoreTests(ReadOnlyTargetRules Target) : base(Target, true)
	{
		PrivateDependencyModuleNames.AddRange(
			[
				"Core"
			]);

		// NessCore only supports Win64, platform extensions call AddNessDependencies for their platform
		if (Target.Platform == UnrealTargetPlatform.Win64)
		{
			AddNessDependencies();
		}

		if (Target.bBuildWithEditorOnlyData)
		{
			PrivateDependencyModuleNames.AddRange(["DesktopPlatform"]);
		}
	}

	protected void AddNessDependencies()
	{
		PrivateDependencyModuleNames.Add("NessCore");
	}
}
