// Copyright Epic Games, Inc. All Rights Reserved.

using System.IO;
using UnrealBuildTool;

namespace UnrealBuildTool.Rules
{
	public class EntityRegistryTestSuite : ModuleRules
	{
		public EntityRegistryTestSuite(ReadOnlyTargetRules Target) : base(Target)
		{
			SetupVerse("/UnrealEngine.com", VerseScope.InternalAPI);

			PublicDependencyModuleNames.AddRange(
				new string[]
				{
					"Core",
					"VerseNative",
					"uLangCore"
				});

			PrivateDependencyModuleNames.AddRange(
				new string[] {
					"Component",
					"CoreUObject",
					"Engine",
					"Entity",
					"EntityRegistry",
					"EntityTestSuite",
					"EpicGamesTemporary",
					"Execution",
					"Verse",
					"VerseSimulationMetadata",
					"VerseTags",
				});

			if (Target.bBuildEditor == true)
			{
				PrivateDependencyModuleNames.Add("TypedElementFramework");
			}
		}
	}
}
