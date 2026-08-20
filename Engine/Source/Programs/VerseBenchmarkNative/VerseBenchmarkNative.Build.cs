// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class VerseBenchmarkNative : ModuleRules
{
	public VerseBenchmarkNative(ReadOnlyTargetRules Target) : base(Target)
	{
		SetupVerse("/Verse.org/Benchmarks", VerseScope.InternalAPI);

		PrivateDependencyModuleNames.AddRange(new string[]
		{
			"Core",
			"CoreUObject",
			"VerseNative",
		});

		CppCompileWarningSettings.UnsafeTypeCastWarningLevel = WarningLevel.Error;
	}
}
