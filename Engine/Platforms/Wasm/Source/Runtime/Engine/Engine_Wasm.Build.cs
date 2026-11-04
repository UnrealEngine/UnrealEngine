// Copyright Epic Games, Inc. All Rights Reserved.
// The Rad and Vorbis decoders and their libraries stay out of the browser build. Bink stays in
// (BinkAudioDecoder_Wasm.Build.cs): the Wasm cook writes every wave as BINKA by default. Opus stays in too
// (libOpus_Wasm.Build.cs links the web build of libOpus): a wave set to Opus compression cooks as OPUS.

using UnrealBuildTool;

public class Engine_Wasm : Engine
{
	public Engine_Wasm(ReadOnlyTargetRules Target) : base(Target)
	{
		DynamicallyLoadedModuleNames.RemoveAll(new System.Collections.Generic.List<string> {
			"RadAudioDecoder", "VorbisAudioDecoder" }.Contains);
	}
}
