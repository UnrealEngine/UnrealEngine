// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class MaterialBakingTests : ModuleRules
{
	public MaterialBakingTests(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		PrivateDependencyModuleNames.AddRange(new string[]
		{
			"Core",
			"CoreUObject",
			"Engine",
			"MaterialBaking",
			"MeshDescription",
			"StaticMeshDescription",
			"RenderCore",
			"RHI",
			"ModularTestFramework",
		});
	}
}
