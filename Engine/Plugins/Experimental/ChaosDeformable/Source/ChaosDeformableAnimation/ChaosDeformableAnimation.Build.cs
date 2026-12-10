// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
