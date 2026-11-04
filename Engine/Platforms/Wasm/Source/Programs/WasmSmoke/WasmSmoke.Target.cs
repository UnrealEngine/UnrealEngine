// Copyright Epic Games, Inc. All Rights Reserved.
// UE's Core and CoreUObject as WebAssembly, run in Node and in headless Chrome.

using UnrealBuildTool;

[SupportedPlatforms("Wasm", "Win64")]
public class WasmSmokeTarget : TargetRules
{
	public WasmSmokeTarget(TargetInfo Target) : base(Target)
	{
		Type = TargetType.Program;
		IncludeOrderVersion = EngineIncludeOrderVersion.Latest;
		DefaultBuildSettings = BuildSettingsVersion.Latest;
		LinkType = TargetLinkType.Monolithic;
		LaunchModuleName = "WasmSmoke";

		bBuildDeveloperTools = false;
		bBuildWithEditorOnlyData = false;
		bCompileAgainstEngine = false;
		bCompileAgainstCoreUObject = true;
		bCompileAgainstApplicationCore = false;
		bCompileICU = false;
		bIsBuildingConsoleApplication = true;

		WasmPlatform.bNodeSmoke = true;
	}
}
