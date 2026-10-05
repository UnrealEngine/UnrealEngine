// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class NessEngine : ModuleRules
{
	public NessEngine(ReadOnlyTargetRules Target) : base(Target)
	{
		CppStandard = CppStandardVersion.Cpp20;

		PrivateDependencyModuleNames.AddRange(
			new string[] {
				"Core",
				"CoreUObject",
				"CorePreciseFP",
				"Engine",
				"GameplayAbilities",
				"MovieScene",
				"Niagara",
				"NessCore",
				"NessUObject",
				"Projects",
				"RigVM",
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
