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
				// ETickingGroup: ExecutionManager.h keys the EndFrame phase one past the engine's tick groups.
				"Engine",
				"VerseNative",
				"VerseEngine",
				// FVersePredictsFunction and FVersePredictsID in VerseExecution.h.
				"VersePredicts",
			});

		PrivateDependencyModuleNames.AddRange(
			new string[] {
				"CoreUObject",
				"uLangCore",
				"Verse",
			});
	}
}



