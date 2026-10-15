// Copyright Epic Games, Inc. All Rights Reserved.

using System.IO;
using UnrealBuildTool;

public class VersePerception : ModuleRules
{
	public VersePerception(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;
		
		SetupVerse("/Verse.org/Perception", VerseScope.InternalAPI);
		
		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"AIModule",
				"Core",
				"CoreUObject",
				"Engine",
				"Execution",
				"Verse",
				"VerseColors",
				"VerseNative",
				"VerseSimulation",
				"VerseSpatialMath",
				"VerseTags"
			}
		);

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"ActorEntity",
				"Chaos",
				"Component",
				"Entity",
				"EntitySimulation",
				"PhysicsCore",
				"Solaris",
				"uLangCore",
				"VerseEngine",
				"VersePredicts",
			}
		);
	}
}
