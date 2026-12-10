// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using UnrealBuildTool;

public class ChaosDeformable : ModuleRules
{
	public ChaosDeformable(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;		
		
		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"CoreUObject",
				"Chaos",
				"ChaosCloth",  // Simulation mesh and constraint set in the public solver headers
				"ChaosCore",
				"ChaosFlesh",
				"Engine",
				"InputCore",
				// ... add other public dependencies that you statically link with here ...
			}
			);
		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"ClothingSystemRuntimeCommon",
				"ClothingSystemRuntimeInterface",
				// ... add private dependencies that you statically link with here ...	
			}
			);
	}
}
