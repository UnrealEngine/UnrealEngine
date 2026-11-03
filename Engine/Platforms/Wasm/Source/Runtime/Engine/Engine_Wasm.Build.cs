// Copyright Epic Games, Inc. All Rights Reserved.
// w161 (Docs/Plans/browser-port.md P5.2, section 2): the Rad, Vorbis and Opus decoders and their libraries stay out of the
// browser build. w173: Bink stays in (BinkAudioDecoder_Wasm.Build.cs): the Wasm cook writes every wave as BINKA.

using UnrealBuildTool;

public class Engine_Wasm : Engine
{
	public Engine_Wasm(ReadOnlyTargetRules Target) : base(Target)
	{
		DynamicallyLoadedModuleNames.RemoveAll(new System.Collections.Generic.List<string> {
			"RadAudioDecoder", "VorbisAudioDecoder", "OpusAudioDecoder" }.Contains);
	}
}
