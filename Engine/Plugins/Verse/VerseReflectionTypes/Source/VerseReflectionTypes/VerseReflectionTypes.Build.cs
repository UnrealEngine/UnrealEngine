// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class VerseReflectionTypes : ModuleRules
{
	public VerseReflectionTypes(ReadOnlyTargetRules Target) : base(Target)
	{
		SetupVerse("/UnrealEngine.com/Reflection", VerseScope.InternalAPI);

		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"CoreUObject",
				"VerseNative",
			});

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"Engine",
			});
	}
}
