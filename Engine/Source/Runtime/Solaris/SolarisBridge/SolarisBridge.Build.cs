// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealBuildTool;

public class SolarisBridge : ModuleRules
{
	public SolarisBridge( ReadOnlyTargetRules Target ) : base(Target)
	{
		bRequiresImplementModule = true;
		BinariesSubFolder = "NotForLicensees";
		PublicDependencyModuleNames.AddRange(new string[]{
			"VerseCompiler",
			"uLangCore",
			"uLangDigests"
		});
		PrivateDependencyModuleNames.AddRange(new string[]{
			"Core",
		});

		CppCompileWarningSettings.SwitchUnhandledEnumeratorWarningLevel = WarningLevel.Error;
		CppCompileWarningSettings.UnsafeTypeCastWarningLevel = WarningLevel.Error;
	}
}
