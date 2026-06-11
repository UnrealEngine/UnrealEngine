// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

namespace UnrealBuildTool.Rules
{
	public class VerseTagsTestSuite : ModuleRules
	{
		public VerseTagsTestSuite(ReadOnlyTargetRules Target) : base(Target)
		{
			SetupVerse("/Verse.org/Simulation/Tags/VerseTagsTestSuite", VerseScope.InternalAPI);

			PublicDependencyModuleNames.AddRange(
				new string[]
				{
					"Core",
					"VerseNative",
					"Verse",
					"VerseTags",
				});


			PrivateDependencyModuleNames.AddRange(
				new string[] {
					"CoreUObject",
					"Engine",
					"VerseSimulationMetadata",
				});
		}
	}
}