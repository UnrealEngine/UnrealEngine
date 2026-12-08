// Copyright Epic Games, Inc. All Rights Reserved.

using System.IO;
using UnrealBuildTool;

public class RadAudioDecoder_Wasm : RadAudioDecoder
{
    protected override string[] GetRadAudioPlatformString(ReadOnlyTargetRules Target, out bool bIsWindowsLib)
    {
        bIsWindowsLib = false;
        return new string[] {"wasm64"};
    }

	public RadAudioDecoder_Wasm(ReadOnlyTargetRules Target) : base(Target)
	{

	}
}
