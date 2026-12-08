// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;
using System.IO;

public class Vorbis_Wasm : Vorbis
{
	public Vorbis_Wasm(ReadOnlyTargetRules Target) : base(Target)
	{
		PublicAdditionalLibraries.Add(VorbisLibPath + "/libvorbis" + Target.WasmOptimizationSuffix + Target.WasmMemoryModeSuffix + ".a");
	}
}
