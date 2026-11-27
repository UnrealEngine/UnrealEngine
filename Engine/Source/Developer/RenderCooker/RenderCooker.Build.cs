// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

// Cooks rendering resources. Plugs itself into the cook steps of the Cooker module when it is loaded.
[SupportedPlatforms(UnrealPlatformClass.Desktop)]
[SupportedTargetTypes(TargetType.Editor, TargetType.Program)]
public class RenderCooker : ModuleRules
{
	public RenderCooker(ReadOnlyTargetRules Target) : base(Target)
	{
		PublicDependencyModuleNames.AddRange([
			"Cooker",
			"Core",
			"CoreUObject",
		]);

		PrivateDependencyModuleNames.AddRange([
			"AssetRegistry",
			"CookOnTheFly",
			"CookOnTheFlyNetServer",
			"DerivedDataCache",
			"DeveloperToolSettings",
			"EngineCore",
			"IoStoreUtilities",
			"Json",
			"MainLoop",
			"Projects",
			"RenderCore",
			"RenderScene",
			"RHI",
			"SandboxFile",
			"ShaderCompiling",
			"TargetPlatform",
			"Zen",
		]);
	}

	// The tests cook in the process Tests/RenderCookerTestSetup.cpp starts, with the shader format it compiles for
	public override void PrepareModuleForImplicitTests(TestModuleRules TestModule)
	{
		TestModule.PrivateDependencyModuleNames.AddRange(["ApplicationCore", "ShaderFormatD3D", "ShaderPreprocessor", "WindowsTargetPlatform"]);
	}
}
