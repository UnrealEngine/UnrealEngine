// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using System.IO;
using UnrealBuildTool;

public class BinkAudioDecoder_Wasm : BinkAudioDecoder
{
	protected override string GetLibrary(ReadOnlyTargetRules Target)
    {
        return Path.Combine(GetModuleDirectoryForSubClass(GetType()).FullName, "..", "SDK", "BinkAudio", "Lib", "binka_ue_decode_emscripten64_static.a");
    }

	public BinkAudioDecoder_Wasm(ReadOnlyTargetRules Target) : base(Target)
	{

	}
}
