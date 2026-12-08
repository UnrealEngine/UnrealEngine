// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class VerseTestScriptRunner : ModuleRules
{
	public VerseTestScriptRunner(ReadOnlyTargetRules Target) : base(Target)
	{
		PublicDependencyModuleNames.AddRange(new string[]{
			"Core",
			"CoreUObject",
			"ModularTestFramework",
		});

		PrivateDependencyModuleNames.AddRange(new string[]{
			"AutoRTFM",
			"Engine",
			"Projects",
			"VerseTestScriptCore",
		});
	}
}
