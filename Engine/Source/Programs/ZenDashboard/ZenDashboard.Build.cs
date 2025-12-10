// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class ZenDashboard : ModuleRules
{
	public ZenDashboard(ReadOnlyTargetRules Target) : base(Target)
	{
		bTreatAsEngineModule = true;
		PrivateDefinitions.Add("WITH_CURL=1");

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"ApplicationCore",
				"Core",
				"Json",
				"Projects",
				"Slate",
				"SlateCore",
				"StandaloneRenderer",
				"StorageServerWidgets",
				"Zen",
				"HTTP"
			});

		if (Target.IsInPlatformGroup(UnrealPlatformGroup.Linux))
		{
			PrivateDependencyModuleNames.AddRange(
				new string[]
				{
					"UnixCommonStartup"
				}
			);
		}

		if (Target.Platform.IsInGroup(UnrealPlatformGroup.Windows) && Target.WindowsPlatform.bUseXCurl)
		{
			PublicDependencyModuleNames.Add("XCurl");
		}
		else
		{
			AddEngineThirdPartyPrivateStaticDependencies(Target, "libcurl");
		}

		AddEngineThirdPartyPrivateStaticDependencies(Target, "OpenSSL");
		PublicIncludePathModuleNames.Add("Launch");
	}
}
