// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class StateMachinePatterns : ModuleRules
{
	public StateMachinePatterns(ReadOnlyTargetRules Target) : base(Target)
	{
		SetupVerse("/UnrealEngine.com/StateMachine", VerseScope.InternalAPI);

		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;
		bAllowUETypesInNamespaces = true;

		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"VerseNative",
			}
			);

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"CoreUObject",
				"Engine",
				"Projects",
				"Solaris",
				"uLangCore",
				"Verse",
				"VerseEngine",
				"VerseStateMachine",
			}
			);
	}
}
