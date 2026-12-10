// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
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
			TestMetadata.SupportedPlatforms.Add(UnrealTargetPlatform.Linux);

			string PlatformCompilationArgs;
			foreach (var Platform in UnrealTargetPlatform.GetValidPlatforms())
			{
				PlatformCompilationArgs = "-allmodules";
				TestMetadata.PlatformCompilationExtraArgs.Add(Platform, PlatformCompilationArgs);
			}

			TestMetadata.PlatformTags.Add(UnrealTargetPlatform.Win64, "[Ness]");
			TestMetadata.PlatformTags.Add(UnrealTargetPlatform.Linux, "[Ness]");
		}
	}
	public NessCoreTests(ReadOnlyTargetRules Target) : base(Target, true)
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
