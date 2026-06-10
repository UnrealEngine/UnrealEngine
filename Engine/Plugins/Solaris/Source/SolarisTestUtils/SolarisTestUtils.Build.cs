// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class SolarisTestUtils : ModuleRules
{
	public SolarisTestUtils(ReadOnlyTargetRules Target) : base(Target)
	{
		BinariesSubFolder = "NotForLicensees";
		PublicDependencyModuleNames.AddRange(new string[]{
			"Core",
			"CoreUObject",
			"VerseNative",
		});

		CppCompileWarningSettings.SwitchUnhandledEnumeratorWarningLevel = WarningLevel.Error;
		CppCompileWarningSettings.UnsafeTypeCastWarningLevel = WarningLevel.Error;
	}
}
