// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class Vehicle : ModuleRules
{
	public Vehicle(ReadOnlyTargetRules Target) : base(Target)
	{
		SetupVerse("/UnrealEngine.com/Vehicles", VerseScope.InternalAPI);

		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"Component",
				"Core",
				"CoreUObject",
				"Entity",
				"Execution",
				"NetCore",
				"Verse",
				"VerseEngine",
				"VerseNative",
				"VerseSimulation",
				"VerseTags",
			});

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"ActorEntity",
				"Engine",
			});
	}
}
