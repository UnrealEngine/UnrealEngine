// Copyright Epic Games, Inc. All Rights Reserved.
using UnrealBuildTool;

public class MathCoreTests : TestModuleRules
{
	static MathCoreTests()
	{
		if (InTestMode)
		{
			TestMetadata = new Metadata
			{
				TestName = "MathCore",
				TestShortName = "MathCore",
				ReportType = "testdata"
			};
			TestMetadata.SupportedPlatforms.Add(UnrealTargetPlatform.Linux);
			TestMetadata.SupportedPlatforms.Add(UnrealTargetPlatform.Mac);
			TestMetadata.SupportedPlatforms.Add(UnrealTargetPlatform.Android);
			TestMetadata.SupportedPlatforms.Add(UnrealTargetPlatform.IOS);

			TestMetadata.ModularLinkingPlatforms.Add(UnrealTargetPlatform.Win64);

			string PlatformCompilationArgs;
			foreach (var Platform in UnrealTargetPlatform.GetValidPlatforms())
			{
				if (Platform == UnrealTargetPlatform.Android)
				{
					PlatformCompilationArgs = "-allmodules -architectures=arm64";
				}
				else
				{
					PlatformCompilationArgs = "-allmodules";
				}
				TestMetadata.PlatformCompilationExtraArgs.Add(Platform, PlatformCompilationArgs);
			}
			TestMetadata.PlatformsRunUnsupported.Remove(UnrealTargetPlatform.Android);
		}
	}

	public MathCoreTests(ReadOnlyTargetRules Target) : base(Target, InUsesCatch2:true)
	{
		PrivateDependencyModuleNames.AddRange(
			[
				"Core",
				"MathCore",
			]);

		if (Target.Platform == UnrealTargetPlatform.IOS)
		{
			PrivateDependencyModuleNames.AddRange([ "ApplicationCore", "CoreUObject" ]);
		}
	}
}