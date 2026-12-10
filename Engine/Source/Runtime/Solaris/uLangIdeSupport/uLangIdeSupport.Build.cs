// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealBuildTool;

public class uLangIdeSupport : ModuleRules
{
	public uLangIdeSupport(ReadOnlyTargetRules Target) : base(Target)
	{
		// This module only has header files, so treat it as an external module that UBT shouldn't
		// compile, but can be used as a dependency for its include paths.
		Type = ModuleType.External;
		CppCompileWarningSettings.ModuleIncludePathWarningLevel = WarningLevel.Off;

		PublicDependencyModuleNames.AddRange(
			new string[] {
				"VerseCompiler",
				"uLangCore"
			}
		);

		PublicIncludePaths.Add(ModuleDirectory + "/Public");

		CppCompileWarningSettings.SwitchUnhandledEnumeratorWarningLevel = WarningLevel.Error;
		CppCompileWarningSettings.UnsafeTypeCastWarningLevel = WarningLevel.Error;
	}
}
