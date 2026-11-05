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

		// The Tint kit: include/ (ue_tint.h) and lib/<host>/ (the in-process library, <host> = <platform>/<architecture>/Release).
		// Nothing is staged: the library is linked in, and the Tint executables (bin/<host>/, used only with WEBGPU_TINT_INPROCESS=0
		// or for a call the library cannot make) are found in the kit by ShaderFormatWGSL.cpp
		string TintRoot = Path.Combine(EngineDirectory, "Platforms", "Wasm", "Source", "ThirdParty", "Tint", "chromium-8059");
		string TintHostDir = null;
		string TintLibraryName = null;
		if (Target.Platform == UnrealTargetPlatform.Win64)
		{
			TintHostDir = Path.Combine("Win64", "x64", "Release");
			TintLibraryName = "ue_tint.lib";
		}
		else if (Target.Platform == UnrealTargetPlatform.Mac)
		{
			TintHostDir = Path.Combine("Mac", "arm64", "Release");
			TintLibraryName = "libue_tint.a";
		}
		else if (Target.Platform == UnrealTargetPlatform.Linux)
		{
			TintHostDir = Path.Combine("Linux", "x86_64", "Release");
			TintLibraryName = "libue_tint.a";
		}

		// ue_tint.h, its C API (plain C: no Tint or SPIRV-Tools header reaches this module)
		PrivateIncludePaths.Add(Path.Combine(TintRoot, "include"));
		// ue_tint, the in-process Tint, linked in on Win64, Mac and Linux (one archive per host with only the UETint_* symbols
		// global); any other host runs the Tint executables
		bool bWithUeTint = TintHostDir != null;
		PrivateDefinitions.Add("WITH_UE_TINT=" + (bWithUeTint ? "1" : "0"));
		if (bWithUeTint)
		{
			if (Target.Platform == UnrealTargetPlatform.Win64)
			{
				// Static linking on Windows: ue_tint.h declares the C API without dllimport
				PrivateDefinitions.Add("UETINT_STATIC=1");
			}
			PublicAdditionalLibraries.Add(Path.Combine(TintRoot, "lib", TintHostDir, TintLibraryName));
		}

		if (!bWithUeTint)
		{
			PrecompileForTargets = PrecompileTargetsType.None;
		}
	}
}
