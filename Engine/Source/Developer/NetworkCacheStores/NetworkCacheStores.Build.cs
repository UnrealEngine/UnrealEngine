// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;
using System.IO;

[SupportedPlatformGroups("Desktop")]
public class NetworkCacheStores : ModuleRules
{
	public NetworkCacheStores(ReadOnlyTargetRules Target) : base(Target)
	{
		PublicDependencyModuleNames.Add("DerivedDataCache");

		PrivateDependencyModuleNames.AddRange(new string[]
		{
			"Core",
			"DesktopPlatform",
			"DevHttp",
			"Json",
			"SSL",
			"Zen"
		});

		PrivateIncludePathModuleNames.AddRange(new string[]
		{
			"Analytics"
		});

		AddEngineThirdPartyPrivateStaticDependencies(Target, "libcurl");
		AddEngineThirdPartyPrivateStaticDependencies(Target, "OpenSSL");

		PrivateDefinitions.Add($"WITH_S3_DDC_BACKEND={(Target.Platform == UnrealTargetPlatform.Win64 ? 1 : 0)}");

		CppCompileWarningSettings.UnsafeTypeCastWarningLevel = WarningLevel.Error;
	}

	protected override void PrepareModuleForSelectiveTests()
	{
		Target.InnerTestTargetRules.ExclusiveTestModuleNames.Add("DerivedDataCache");
	}
}
