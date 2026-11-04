// Copyright Epic Games, Inc. All Rights Reserved.
// w161 (Docs/Plans/browser-port.md P4.2): the SF_WEBGPU_ES3_1 shader format. HLSL -> DXC (ShaderConductor) SPIR-V ->
// SPIRV-Reflect bindings -> Tint WGSL, packed in the container the WebGPU RHI reads (WebGPUShaderCode.h).

using System.IO;
using UnrealBuildTool;

public class ShaderFormatWGSL : ModuleRules
{
	public ShaderFormatWGSL(ReadOnlyTargetRules Target) : base(Target)
	{
		PrivateIncludePathModuleNames.Add("TargetPlatform");
		// The container header only (no dependency on webgpu.h)
		PrivateIncludePathModuleNames.Add("WebGPURHI");

		PrivateDependencyModuleNames.AddRange(new string[]
		{
			"Core",
			"RenderCore",
			"ShaderCompilerCommon",
			"ShaderPreprocessor",
			"RHI",
		});

		AddEngineThirdPartyPrivateStaticDependencies(Target, "SPIRVReflect");

		if (Target.Platform == UnrealTargetPlatform.Mac || Target.Platform == UnrealTargetPlatform.Linux)
		{
			// Win64 stages Tint through the WebGPU module (with Dawn); Mac and Linux have no Dawn, so the shader format stages its
			// own. Only editors stage it: the tools that load this module (ShaderCompileWorker) run from the same binaries folder,
			// and an installed build fails when two targets produce the same file
			if (Target.Type == TargetType.Editor)
			{
				string TintDir = Target.Platform == UnrealTargetPlatform.Mac
					? Path.Combine(EngineDirectory, "Platforms", "Wasm", "Source", "ThirdParty", "Tint", "chromium-8059", "bin", "Mac", "arm64", "Release")
					: Path.Combine(EngineDirectory, "Platforms", "Wasm", "Source", "ThirdParty", "Tint", "chromium-8059", "bin", "Linux", "x86_64", "Release");
				foreach (string Tint in new[] { "tint", "tint-sm5" })
				{
					RuntimeDependencies.Add("$(TargetOutputDir)/" + Tint, Path.Combine(TintDir, Tint));
				}
			}
		}
		else if (Target.Platform != UnrealTargetPlatform.Win64)
		{
			PrecompileForTargets = PrecompileTargetsType.None;
		}
	}
}
