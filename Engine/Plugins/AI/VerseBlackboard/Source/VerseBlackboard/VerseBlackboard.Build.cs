// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealBuildTool;

public class VerseBlackboard : ModuleRules
{
	public VerseBlackboard(ReadOnlyTargetRules Target) : base(Target)
	{
		SetupVerse("/UnrealEngine.com", VerseScope.PublicAPI);

		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"AIModule",
				"Core",
				"CoreUObject",
				"Engine",
				"Verse",
				"VerseNative",
				"VerseSimulation",
				"VerseSpatialMath",
			}
		);

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"ActorEntity",
				"Component",
				"Entity",
				"Execution",
				"Solaris",
				"uLangCore",
				"VerseEngine",
			}
		);
	}
}
