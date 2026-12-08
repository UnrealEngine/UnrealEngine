// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;
using System.IO;

public class VorbisFile_Wasm : VorbisFile
{
	protected override string LibRootDirectory => PlatformModuleDirectory;
	protected override string VorbisFileLibPath => Path.Combine(LibRootDirectory, VorbisVersion, "lib");

	public VorbisFile_Wasm(ReadOnlyTargetRules Target) : base(Target)
	{
		PublicAdditionalLibraries.Add(Path.Combine(VorbisFileLibPath, $"libvorbisfile{Target.WasmOptimizationSuffix}{Target.WasmMemoryModeSuffix}.a"));
	}
}

