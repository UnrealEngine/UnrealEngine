// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;
using System;
using System.IO;

public class Execution: ModuleRules
{
	public Execution(ReadOnlyTargetRules Target) : base(Target)
	{
		SetupVerse("/Verse.org/SceneGraph", VerseScope.PublicAPI);

		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"VerseNative",
				"VerseEngine",
			});

		PrivateDependencyModuleNames.AddRange(
			new string[] {
				"CoreUObject",
				"uLangCore",
				"Engine",
				"Verse",
			});
	}
}



