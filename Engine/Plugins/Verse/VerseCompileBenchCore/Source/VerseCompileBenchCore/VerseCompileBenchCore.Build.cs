// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class VerseCompileBenchCore : ModuleRules
{
	public VerseCompileBenchCore(ReadOnlyTargetRules Target) : base(Target)
	{
		PublicDependencyModuleNames.AddRange(new string[]{
			"Core",
			"CoreUObject",
		});

		PrivateDependencyModuleNames.AddRange(new string[]{
			"Json",
			"Projects",
			"Solaris",
			"SolarisBridge",
			"uLangCore",
			"uLangUE",
			"Verse",
			"VerseCompiler",
			"VerseNative",
		});

		CppCompileWarningSettings.UnsafeTypeCastWarningLevel = WarningLevel.Error;
	}
}
