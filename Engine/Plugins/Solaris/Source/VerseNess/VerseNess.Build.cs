// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class VerseNess : ModuleRules
{
	public VerseNess(ReadOnlyTargetRules Target) : base(Target)
	{
		bTreatAsEngineModule = true;

		PrivateDependencyModuleNames.AddRange(
			new string[] {
				"Core",
				"CoreUObject",
				"NessCore",
				"NessUObject",
				"VerseNative",
		});
	}
}
