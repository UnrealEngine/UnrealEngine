// Copyright Epic Games, Inc. All Rights Reserved.
// UE 5.9 lane harness (WEB-20), from the large-game web port E4 (8f46d70, cc21424): the link test of the web runtime modules that need no Engine module (ApplicationCore,
// InputCore, SlateCore, Slate, Sockets, HTTP, Icmp, OodleDataCompression, ImageWrapper with libPNG and zlib, FreeType),
// plus small checks of each in Node. The Engine-side modules (AudioMixerWebAudio, BinkAudioDecoder, RadAudioDecoder) are
// compiled in a game target; the audio worklet and the input ring run in Chrome on UE59WebTest.

using UnrealBuildTool;

[SupportedPlatforms("Wasm", "Win64")]
public class WasmRuntimeTestTarget : TargetRules
{
	public WasmRuntimeTestTarget(TargetInfo Target) : base(Target)
	{
		Type = TargetType.Program;
		IncludeOrderVersion = EngineIncludeOrderVersion.Latest;
		DefaultBuildSettings = BuildSettingsVersion.Latest;
		LinkType = TargetLinkType.Monolithic;
		LaunchModuleName = "WasmRuntimeTest";

		bBuildDeveloperTools = false;
		bBuildWithEditorOnlyData = false;
		bCompileAgainstEngine = false;
		bCompileAgainstCoreUObject = true;
		bCompileAgainstApplicationCore = true;
		bCompileICU = false;
		bIsBuildingConsoleApplication = true;

		WasmPlatform.bNodeSmoke = true;
	}
}
