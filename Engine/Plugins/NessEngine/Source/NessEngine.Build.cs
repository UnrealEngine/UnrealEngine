// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class NessEngine : ModuleRules
{
	public NessEngine(ReadOnlyTargetRules Target) : base(Target)
	{

		PrivateDependencyModuleNames.AddRange(
			new string[] {
				"CommonUI",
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
