// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

[SupportedPlatforms("Win64", "Wasm")]
public class WebRHITestsTarget : TargetRules
{
	public WebRHITestsTarget(TargetInfo Target) : base(Target)
	{
		Type = TargetType.Program;
		IncludeOrderVersion = EngineIncludeOrderVersion.Latest;
		DefaultBuildSettings = BuildSettingsVersion.Latest;
		LinkType = TargetLinkType.Monolithic;
		LaunchModuleName = "WebRHITests";

		bBuildDeveloperTools = false;
		bCompileAgainstEngine = false;
		bCompileAgainstCoreUObject = false;
		bCompileICU = false;
		bNeedsExtraShaderFormatsOverride = true;
		bIsBuildingConsoleApplication = true;
		bUseLoggingInShipping = true;

		if (Target.Platform.ToString() == "Wasm")
		{
			WasmPlatform.PthreadPoolSize = 8;
		}
	}
}
