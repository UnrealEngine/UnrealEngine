// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class VerseProgramHostServices : ModuleRules
{
	public VerseProgramHostServices(ReadOnlyTargetRules Target) : base(Target)
	{
		// NOTE: (yiliang.siew) This is now required to be set in order to bring in headers for macOS with the new portable toolchain.
		bRequiresPlatformSDK = true;
		bRequiresImplementModule = false;

		PublicDependencyModuleNames.AddRange(
			new string[] {
				"VerseCompiler",
				"uLangCore",
			}
		);

		if (Target.Platform == UnrealTargetPlatform.Linux)
		{
			PublicSystemLibraries.Add("dl");
		}
		if (Target.Platform == UnrealTargetPlatform.Mac)
		{
			PublicFrameworks.Add("Foundation");
		}

		AutoRTFM.DefaultMode = AutoRTFMMode.Disabled;

		CppCompileWarningSettings.SwitchUnhandledEnumeratorWarningLevel = WarningLevel.Error;
		CppCompileWarningSettings.UnsafeTypeCastWarningLevel = WarningLevel.Error;
	}
}
