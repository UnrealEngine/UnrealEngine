// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealBuildTool;

public class VerseTestingUtilities : ModuleRules
{
	public VerseTestingUtilities(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		SetupVerse("/Verse.org/SceneGraph", VerseScope.InternalAPI);

		PublicDependencyModuleNames.AddRange
		(
			new string[]
			{
				"Core",
				"CoreUObject",
				"Engine"
			}
		);

		PrivateDependencyModuleNames.AddRange
		(
			new string[]
			{
				"Entity",
				"EntitySimulation",
				"Execution",
				"uLangCore",
				"Verse",
				"VerseEngine",
				"VerseNative",
				"VerseSpatialMath",
				"IrisCore",
				"EpicGamesTemporary"
			}
		);

		SetupIrisSupport(Target);
	}
}
