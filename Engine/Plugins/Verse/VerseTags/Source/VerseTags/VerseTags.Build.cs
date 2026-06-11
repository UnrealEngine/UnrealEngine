// Copyright Epic Games, Inc. All Rights Reserved.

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

		if (Target.Type == TargetType.Editor)
		{
			PrivateDependencyModuleNames.Add("PropertyEditor");
			PrivateDependencyModuleNames.Add("UnrealEd");
		}

		SetupModulePhysicsSupport(Target);
	}
}
