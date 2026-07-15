// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class NessEngine : ModuleRules
{
	public NessEngine(ReadOnlyTargetRules Target) : base(Target)
	{
		bDisableStaticAnalysis = true;

		CppStandard = CppStandardVersion.Cpp20;

		PrivateDependencyModuleNames.AddRange(
			new string[] {
				"Core",
				"CoreUObject",
				"CorePreciseFP",
				"Engine",
				"GameplayAbilities",
				"Niagara",
				"NessCore",
				"NessUObject",
				"SandboxFile",
				"StateTreeModule"
		});

		if (Target.bBuildEditor == true)
		{
			PrivateDependencyModuleNames.Add("UnrealEd");
			PrivateDependencyModuleNames.Add("BlueprintGraph");
		}
	}
}
