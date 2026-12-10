// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealBuildTool;

public class VerseSpatialMath : ModuleRules
{
	public VerseSpatialMath(ReadOnlyTargetRules Target) : base(Target)
	{
		SetupVerse("/Verse.org", VerseScope.PublicAPI, VerseVNI.Disabled);
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"CorePreciseFP",
				"VerseNative",
			}
		);

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"CoreUObject",
				"EpicGamesEngineRestricted",
				"Solaris",
				"uLangCore",
				"Verse",
				"VerseSimulationMetadata",
			}
		);

		if (Target.bBuildWithEditorOnlyData || Target.Type == TargetType.Server)
		{
			PrivateDependencyModuleNames.Add("VerseCompiler");
		}
	}
}
