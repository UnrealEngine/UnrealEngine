// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class HairStrandsTests : ModuleRules
{
	public HairStrandsTests(ReadOnlyTargetRules Target) : base(Target)
	{
		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"AnimationCore",
				"Core",
				"CoreUObject",
				"CQTest",
				"Engine",
				"GeometryCache",
				"HairStrandsCore",
				"HairStrandsEditor",
				"Json",
				"MeshDescription",
				"Projects",
				"RenderCore",
				"Renderer",
				"RHI",
				"SkeletalMeshDescription",
				"StaticMeshDescription",
				"TargetPlatform",
				"UnrealEd",
			});
	}
}
