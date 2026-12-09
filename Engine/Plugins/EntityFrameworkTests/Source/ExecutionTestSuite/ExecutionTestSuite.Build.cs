// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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



