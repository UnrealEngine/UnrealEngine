// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class MoverAnimNext : ModuleRules
{
	public MoverAnimNext(ReadOnlyTargetRules Target) : base(Target)
	{
		bAllowUETypesInNamespaces = true;

		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"Mover",
				"UAF",
				"UAFAnimNode",
				"PoseSearch"
			}
			);
			
		
		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"CoreUObject",
				"RigVM",
				"Engine",
				"Chaos",
				"PhysicsCore",
				"DeveloperSettings",
				"AnimationCore",
				"ChaosMover",
				"GameplayTags",
				"UAFAnimGraph"
			}
			);

		if (Target.bBuildEditor == true)
		{
			PrivateDependencyModuleNames.AddRange(
				new string[]
				{
					"RigVMDeveloper"
				}
			);
		}

		SetupGameplayDebuggerSupport(Target);
	}
}
