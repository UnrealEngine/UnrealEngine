// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
				"GameplayTags",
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
