// Copyright Epic Games, Inc. All Rights Reserved.
// The SF_WEBGPU_ES3_1 shader format. HLSL -> DXC (ShaderConductor) SPIR-V ->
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

		if (Target.Platform == UnrealTargetPlatform.Win64 || Target.Platform == UnrealTargetPlatform.Mac || Target.Platform == UnrealTargetPlatform.Linux)
		{
			// Tint runs from the kit (FindTint); listing it in place carries it into installed builds and binary archives
			// without a copy beside the engine binaries
			string TintDir = Target.Platform == UnrealTargetPlatform.Win64
				? Path.Combine(EngineDirectory, "Platforms", "Wasm", "Source", "ThirdParty", "WebGPU", "lib", "Win64")
				: Target.Platform == UnrealTargetPlatform.Mac
					? Path.Combine(EngineDirectory, "Platforms", "Wasm", "Source", "ThirdParty", "Tint", "chromium-8059", "bin", "Mac", "arm64", "Release")
					: Path.Combine(EngineDirectory, "Platforms", "Wasm", "Source", "ThirdParty", "Tint", "chromium-8059", "bin", "Linux", "x86_64", "Release");
			string Extension = Target.Platform == UnrealTargetPlatform.Win64 ? ".exe" : "";
			foreach (string Tint in new[] { "tint", "tint-sm5" })
			{
				RuntimeDependencies.Add(Path.Combine(TintDir, Tint + Extension));
			}
		}
		else if (Target.Platform != UnrealTargetPlatform.Win64)
		{
			PrecompileForTargets = PrecompileTargetsType.None;
		}
	}
}
