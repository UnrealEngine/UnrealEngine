// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealBuildTool;

namespace UnrealBuildTool.Rules
{
	public class ComponentTestSuite : ModuleRules
	{
		public ComponentTestSuite(ReadOnlyTargetRules Target) : base(Target)
		{
			SetupVerse("/UnrealEngine.com", VerseScope.InternalAPI);

			PublicDependencyModuleNames.AddRange(
				new string[]
				{
					"Core",
					"VerseNative",
					"Verse",
				});


			PrivateDependencyModuleNames.AddRange(
				new string[] {
					"Component",
					"CoreUObject",
					"Engine",
					"Entity",
					"EntityLevel",
					"EntityTestSuite",
					"EpicGamesTemporary",
					"Execution",
					"Landscape",
					"Niagara",
					"VerseAssets",
					"VerseSpatialMath",
					"VerseTags",
					"VerseTagsTestSuite",
				});

			if (Target.bBuildEditor == true)
			{
				PrivateDependencyModuleNames.Add("ActorEntity");
				PrivateDependencyModuleNames.Add("UnrealEd");
				PrivateDependencyModuleNames.Add("TypedElementFramework");
			}
		}
	}
}