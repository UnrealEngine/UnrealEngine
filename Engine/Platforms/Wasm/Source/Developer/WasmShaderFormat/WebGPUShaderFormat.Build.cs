// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

[SupportedPlatforms(UnrealPlatformClass.Desktop)]
[SupportedTargetTypes(TargetType.Editor, TargetType.Program)]
[FileSetWatch("ShaderCacheCode", "**/*.h", "**/*.cpp")]
public class WebGPUShaderFormat : ModuleRules
{
	public WebGPUShaderFormat(ReadOnlyTargetRules Target) : base(Target)
	{
		if (!Target.bBuildWithEditorOnlyData)
		{
			throw new BuildException($"Unable to instantiate {Name} module for non-editor-only-data targets.");
		}

		BinariesSubFolder = "Wasm";
		SDKVersionRelevantPlatforms.Add(UnrealTargetPlatform.Wasm);

		PrivateIncludePathModuleNames.Add("TargetPlatform");

		// Do not link the module (as that would require the vulkan dll), only the include paths
		PublicIncludePathModuleNames.Add("WebGPURHI");

		PrivateDependencyModuleNames.AddRange(
			new string[] {
				"Core",
				"RenderCore",
				"ShaderBuild",
				"ShaderCompilerCommon",
				"ShaderPreprocessor",
				"RHI", // @todo platplug: This would not be needed if we could move FDataDriveShaderPlatformInfo (and ERHIFeatureLevel) into RenderCore or maybe its own module?
			}
			);

		if (Target.Platform == UnrealTargetPlatform.Mac || Target.Platform == UnrealTargetPlatform.Win64 || Target.Platform == UnrealTargetPlatform.Linux)
		{
			AddEngineThirdPartyPrivateStaticDependencies(Target, "ShaderConductorBinaries", "SPIRVReflect");
		}

		if (Target.Platform != UnrealTargetPlatform.Win64 &&
			Target.Platform != UnrealTargetPlatform.Android &&
			!Target.IsInPlatformGroup(UnrealPlatformGroup.Linux) &&
			Target.Platform != UnrealTargetPlatform.Mac)
		{
			PrecompileForTargets = PrecompileTargetsType.None;
		}

		// Needed for SpirVShaderCompiler.inl
		PrivateIncludePaths.Add(System.IO.Path.Combine(GetModuleDirectory("VulkanShaderFormat"), "Private"));

//		AddEngineThirdPartyPrivateStaticDependencies(Target, "Vulkan");
	}
}
