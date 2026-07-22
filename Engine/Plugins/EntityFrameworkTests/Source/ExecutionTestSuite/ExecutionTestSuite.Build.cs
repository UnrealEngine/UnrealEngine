// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;
using System;
using System.IO;

public class ExecutionTestSuite: ModuleRules
{
	public ExecutionTestSuite(ReadOnlyTargetRules Target) : base(Target)
	{
		SetupVerse("/UnrealEngine.com", VerseScope.InternalAPI);

		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"VerseNative",				
			});

		PrivateDependencyModuleNames.AddRange(
			new string[] {
				"CoreUObject",
				"uLangCore",
				"Engine",
				"Verse",
				"Execution",
				"Entity",
				"EntityTestSuite",
				"VerseTags",
				"VerseEngine"
			});
	}
}



