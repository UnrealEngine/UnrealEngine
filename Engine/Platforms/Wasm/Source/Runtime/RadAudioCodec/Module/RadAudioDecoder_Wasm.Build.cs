// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
