// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealBuildTool;

public class VerseTags : ModuleRules
{	public VerseTags(ReadOnlyTargetRules Target) : base(Target)
	{
		SetupVerse("/Verse.org/Simulation", VerseScope.PublicAPI);

		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;
		
		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"GameFeatures",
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
				"SolarisLoadCompiler",
				"uLangCore",
				"Verse",
				"VerseEngine",
				"VerseSimulationMetadata",
			}
			);

		if (Target.bBuildEditor)
		{
			PrivateDependencyModuleNames.Add("PropertyEditor");
			PrivateDependencyModuleNames.Add("UnrealEd");
		}

		SetupModulePhysicsSupport(Target);
	}
}
