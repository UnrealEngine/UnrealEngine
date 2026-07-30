// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class CharacterMeshConformer : ModuleRules
{
	public CharacterMeshConformer(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(new string[]
		{
			"Core",
			"CoreUObject",
			"Engine",
		});

		PrivateDependencyModuleNames.AddRange(new string[]
		{
			"DynamicMesh",
			"GeometryCore",
			"MeshDescription",
			"SkeletalMeshDescription",
			"UnrealEd",
			"RigLogicModule",
		});
	}
}