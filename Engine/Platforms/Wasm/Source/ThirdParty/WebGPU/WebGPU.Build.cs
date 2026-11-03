// Copyright Epic Games, Inc. All Rights Reserved.
// w161 (Docs/Plans/browser-port.md P2.1): webgpu.h. Win64: Dawn chromium/8059 (webgpu_dawn.dll, staged into lib/Win64 by
// the game clone's Tools/Web/stage_dawn.ps1). Wasm: Dawn's emdawnwebgpu port of the same revision, linked through
// --use-port (Engine/Platforms/Wasm/Build/ThirdParty/emdawnwebgpu).

using System.IO;
using UnrealBuildTool;

public class WebGPU : ModuleRules
{
	public WebGPU(ReadOnlyTargetRules Target) : base(Target)
	{
		Type = ModuleType.External;

		if (Target.Platform == UnrealTargetPlatform.Win64)
		{
			PublicSystemIncludePaths.Add(Path.Combine(ModuleDirectory, "include", "Win64"));
			string LibDir = Path.Combine(ModuleDirectory, "lib", "Win64");
			PublicAdditionalLibraries.Add(Path.Combine(LibDir, "webgpu_dawn.lib"));
			PublicDelayLoadDLLs.Add("webgpu_dawn.dll");
			RuntimeDependencies.Add("$(TargetOutputDir)/webgpu_dawn.dll", Path.Combine(LibDir, "webgpu_dawn.dll"));
			RuntimeDependencies.Add("$(TargetOutputDir)/tint.exe", Path.Combine(LibDir, "tint.exe"));
			// the desktop tier's Tint (--allow-non-uniform-subgroups); the shader format looks for it beside tint.exe
			RuntimeDependencies.Add("$(TargetOutputDir)/tint-sm5.exe", Path.Combine(LibDir, "tint-sm5.exe"));
			// Dawn's D3D backends load FXC from the module's own directory (LoadLibraryEx with LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR
			// fails with error 87 on a bare name), so it ships next to webgpu_dawn.dll as UE's D3D RHIs ship it
			RuntimeDependencies.Add("$(TargetOutputDir)/d3dcompiler_47.dll", "$(EngineDir)/Binaries/ThirdParty/Windows/DirectX/x64/d3dcompiler_47.dll");
			PublicDefinitions.Add("WITH_WEBGPU_DAWN_NATIVE=1");
		}
		else if (Target.Platform.ToString() == "Wasm")
		{
			string Package = Path.Combine(EngineDirectory, "Platforms", "Wasm", "Build", "ThirdParty", "emdawnwebgpu");
			PublicSystemIncludePaths.Add(Path.Combine(Package, "webgpu", "include"));
			// Emscripten settings pass through to em++ (WasmToolChain): the port builds webgpu.cpp and adds the JS library
			PublicSystemLibraries.Add("--use-port=" + Path.Combine(Package, "emdawnwebgpu.port.py").Replace('\\', '/'));
			PublicDefinitions.Add("WITH_WEBGPU_DAWN_NATIVE=0");
		}
	}
}
