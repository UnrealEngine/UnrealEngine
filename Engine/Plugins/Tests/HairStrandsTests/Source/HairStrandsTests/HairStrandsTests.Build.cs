// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
