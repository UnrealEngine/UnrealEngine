// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
