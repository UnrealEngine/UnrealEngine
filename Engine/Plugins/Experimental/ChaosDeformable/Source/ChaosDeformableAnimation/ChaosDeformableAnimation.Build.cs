// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class ChaosDeformableAnimation : ModuleRules
{
	public ChaosDeformableAnimation(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		SetupModulePhysicsSupport(Target);

		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"AnimationCore",
				"ChaosDeformable",
				"Core",
				"CoreUObject",
				"Engine",
			}
			);

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"Chaos",
				"ChaosDeformableEngine",
			}
			);
	}
}
