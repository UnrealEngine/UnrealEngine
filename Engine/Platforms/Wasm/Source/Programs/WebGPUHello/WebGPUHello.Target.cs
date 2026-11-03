// Copyright Epic Games, Inc. All Rights Reserved.
// w161 (Docs/Plans/browser-port.md P2.3): the WebGPU RHI test program, natively on Dawn (Win64) and in the browser (Wasm).

using UnrealBuildTool;

[SupportedPlatforms("Wasm", "Win64")]
public class WebGPUHelloTarget : TargetRules
{
	public WebGPUHelloTarget(TargetInfo Target) : base(Target)
	{
		Type = TargetType.Program;
		IncludeOrderVersion = EngineIncludeOrderVersion.Latest;
		DefaultBuildSettings = BuildSettingsVersion.Latest;
		LinkType = TargetLinkType.Monolithic;
		LaunchModuleName = "WebGPUHello";

		bBuildDeveloperTools = false;
		bBuildWithEditorOnlyData = false;
		bCompileAgainstEngine = false;
		bCompileAgainstCoreUObject = true;
		bCompileAgainstApplicationCore = true;
		bCompileICU = false;
		bIsBuildingConsoleApplication = true;
		// The Win64 build needs the WEBGPU_ES3_1 static shader platform name too
		bNeedsExtraShaderFormats = true;

		if (Target.Platform.ToString() == "Wasm")
		{
			// The data-driven platform info the RHI reads, embedded in the module's file system
			WasmPlatform.ExtraLinkArgs = "--embed-file \"" + System.IO.Path.Combine(UnrealBuildBase.Unreal.EngineDirectory.FullName,"Platforms", "Wasm", "Config", "DataDrivenPlatformInfo.ini").Replace('\\', '/') + "@/Engine/Platforms/Wasm/Config/DataDrivenPlatformInfo.ini\"";
		}
	}
}
