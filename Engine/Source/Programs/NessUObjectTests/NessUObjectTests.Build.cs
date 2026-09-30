// Copyright Epic Games, Inc. All Rights Reserved.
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

			string PlatformCompilationArgs;
			foreach (var Platform in UnrealTargetPlatform.GetValidPlatforms())
			{
				PlatformCompilationArgs = "-allmodules";
				TestMetadata.PlatformCompilationExtraArgs.Add(Platform, PlatformCompilationArgs);
			}

			TestMetadata.PlatformTags.Add(UnrealTargetPlatform.Win64, "[Ness]");
		}
	}
	public NessUObjectTests(ReadOnlyTargetRules Target) : base(Target, true)
	{
		PrivateDependencyModuleNames.AddRange(
			[
				"Core",
				"CoreUObject"
			]);

		// NessCore/NessUObject only support Win64, platform extensions call AddNessDependencies for their platform
		if (Target.Platform == UnrealTargetPlatform.Win64)
		{
			AddNessDependencies();
		}

		if (Target.bBuildWithEditorOnlyData)
		{
			// DerivedDataCache + NetworkCacheStores register real cache-store backends so that
			// CoreUObject's bundled DerivedData test (compiled in with every dependency module's
			// Tests folder) can bring up a cache graph instead of fataling (see FoundationTests).
			PrivateDependencyModuleNames.AddRange(["DerivedDataCache", "DesktopPlatform", "NetworkCacheStores"]);
		}
	}

	protected void AddNessDependencies()
	{
		PrivateDependencyModuleNames.AddRange(["NessCore", "NessUObject"]);
	}
}
