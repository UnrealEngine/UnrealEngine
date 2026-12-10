// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
using UnrealBuildTool;

public class NessUObjectTests : TestModuleRules
{
	static NessUObjectTests()
	{
		if (InTestMode)
		{
			TestMetadata = new Metadata
			{
				TestName = "NessUObject",
				TestShortName = "NessUObject",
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
	public NessUObjectTests(ReadOnlyTargetRules Target) : base(Target, true)
	{
		PrivateDependencyModuleNames.AddRange(
			[
				"Core",
				"CoreUObject",
				"NessCore",
				"NessUObject"
			]);

		if (Target.bBuildWithEditorOnlyData)
		{
			// DerivedDataCache + NetworkCacheStores register real cache-store backends so that
			// CoreUObject's bundled DerivedData test (compiled in with every dependency module's
			// Tests folder) can bring up a cache graph instead of fataling (see FoundationTests).
			PrivateDependencyModuleNames.AddRange(["DerivedDataCache", "DesktopPlatform", "NetworkCacheStores"]);
		}
	}
}
