// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;
using System.IO;

public class uLangDAP : ModuleRules
{
	public uLangDAP(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.NoPCHs;
		bRequiresImplementModule = false;
		BinariesSubFolder = "NotForLicensees";

		PublicDependencyModuleNames.AddRange(
			new string[] {
				"Core",
				"uLangCore",
			}
		);

		PrivateDependencyModuleNames.AddRange(
			new string[] {
				"uLangJSON",
			}
		);

		AutoRTFM.DefaultMode = AutoRTFMMode.Disabled;

		CppCompileWarningSettings.SwitchUnhandledEnumeratorWarningLevel = WarningLevel.Error;
		CppCompileWarningSettings.UnsafeTypeCastWarningLevel = WarningLevel.Error;
	}
}
