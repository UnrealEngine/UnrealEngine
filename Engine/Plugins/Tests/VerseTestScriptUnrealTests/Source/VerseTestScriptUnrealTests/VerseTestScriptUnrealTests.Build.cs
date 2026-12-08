// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class VerseTestScriptUnrealTests : ModuleRules
{
	public VerseTestScriptUnrealTests(ReadOnlyTargetRules Target) : base(Target)
	{
		PrivateDependencyModuleNames.AddRange(new string[]{
			"Core",
			"CoreUObject",
			"ModularTestFramework",
			"VerseTestScriptRunner",
		});
	}
}
