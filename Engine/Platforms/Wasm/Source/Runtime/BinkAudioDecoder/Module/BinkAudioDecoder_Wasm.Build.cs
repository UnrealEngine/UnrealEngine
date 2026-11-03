// Copyright Epic Games, Inc. All Rights Reserved.
// w173 (Docs/Plans/browser-lanes.md C3): the Bink Audio decoder for WebAssembly, built from the engine's SDK source by
// Build/BuildThirdParty.py (BinkAudio). Every cooked Wasm wave is BINKA: a wave keeps its own compression type unless the
// format declines the platform, so the [Audio] list in BaseWasmEngine.ini never moved them to ADPCM.

using System.IO;
using UnrealBuildTool;

public class BinkAudioDecoder_Wasm : BinkAudioDecoder
{
	protected override string GetLibrary(ReadOnlyTargetRules Target)
	{
		string Arch = Target.Architecture == UnrealArch.Wasm64 ? "wasm64" : "wasm32";
		return Path.Combine(EngineDirectory, "Platforms", "Wasm", "Build", "ThirdParty", "BinkAudio", Arch, "libBinkAudio.a");
	}

	public BinkAudioDecoder_Wasm(ReadOnlyTargetRules Target) : base(Target)
	{
	}
}
