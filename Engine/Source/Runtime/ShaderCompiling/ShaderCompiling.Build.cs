// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

// Compiles shaders through workers, distributed builds and the job cache. Needs no Engine.
[FileSetWatch("ShaderCacheCode", "Public/**/*.h", "Private/**/*.h", "Private/**/*.cpp")]
public class ShaderCompiling : ModuleRules
{
	public ShaderCompiling(ReadOnlyTargetRules Target) : base(Target)
	{
		PublicDependencyModuleNames.AddRange([
			"Core",
			"CoreUObject",
			"RHI",
			"RenderCore",
		]);

		PrivateDependencyModuleNames.AddRange([
			"Analytics",
			"EngineCore",
			"Json",
			"JsonUtilities",
		]);

		PrivateIncludePathModuleNames.AddRange([
			"DerivedDataCache",
			"DistributedBuildInterface",
			"MaterialShaderQualitySettings",
			"TargetPlatform",
		]);

		if (Target.bBuildEditor)
		{
			PrivateDependencyModuleNames.Add("DerivedDataCache");
		}
	}

	// The tests compile shaders, in the process Tests/ShaderCompilingTestSetup.cpp starts
	public override void PrepareModuleForImplicitTests(TestModuleRules TestModule)
	{
		TestModule.PrivateDependencyModuleNames.AddRange([
			"ApplicationCore",
			"MainLoop",
			"ShaderFormatD3D",
			"ShaderPreprocessor",
			"TargetPlatform",
		]);
	}
}
