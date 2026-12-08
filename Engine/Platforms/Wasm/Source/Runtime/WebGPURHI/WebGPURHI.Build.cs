// Copyright Epic Games, Inc. All Rights Reserved.

using EpicGames.Core;
using System.IO;
using UnrealBuildTool;

public class WebGPURHI : ModuleRules
{
	protected bool bIsWasmPlatform => Target.Platform == UnrealTargetPlatform.Wasm;

	public WebGPURHI(ReadOnlyTargetRules Target) : base(Target)
	{
		int WasmEnabled = bIsWasmPlatform ? 1 : 0;
		PublicDefinitions.Add($"PLATFORM_WASM={WasmEnabled}");
		PublicDefinitions.Add($"UE_PLATFORM_WASM={WasmEnabled}");
		PublicDefinitions.Add("ENABLE_WEBGPU_DEVTOOLS=0");

		if (Target.Platform == UnrealTargetPlatform.Win64)
		{
			AddEngineThirdPartyPrivateStaticDependencies(Target, "DX12");
			AddEngineThirdPartyPrivateStaticDependencies(Target, "Dawn");
		}

		if(bIsWasmPlatform)
		{
			PrivateIncludePaths.Add(Path.Combine(GetModuleDirectory("Dawn"), "emdawnwebgpu", "include"));
		}
		else
		{
			PrivateIncludePaths.Add(Path.Combine(GetModuleDirectory("Dawn"), "Dawn", "include"));
		}

		PrivateDependencyModuleNames.AddAll(
			"Core",
			"RHI",
			"RHICore",
			"RenderCore",
			"TraceLog"
		);

		PrivateIncludePathModuleNames.AddAll(
			"Shaders",
			"RHICore",
			"RHI",
			"RenderCore"
		);

		PublicIncludePathModuleNames.AddAll(
			"Shaders",
			"RHICore",
			"RHI",
			"RenderCore"
		);

		PublicDependencyModuleNames.AddAll(
			"Core",
			"RHI",
			"RHICore",
			"Dawn"
		);
	}
}
