// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class ChaosDeformableBaseEngine : ModuleRules
{
	public ChaosDeformableBaseEngine(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(
			new string[]
			{
				"CoreUObject",
				"Engine",
				"DataflowEngine"
			}
		);

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"RenderCore",
				"RHI"
			}
		);

		PrivateIncludePathModuleNames.AddRange(
			new string[]
			{
				"DerivedDataCache",
				"MeshBuilder"
			}
		);
	}
}
