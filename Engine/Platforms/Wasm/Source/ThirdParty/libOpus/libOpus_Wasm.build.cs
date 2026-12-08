// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;
using System.IO;

public class libOpus_Wasm : libOpus
{
	public libOpus_Wasm(ReadOnlyTargetRules Target) : base(Target)
	{
		PublicAdditionalLibraries.Add(Path.Combine(LibRootDirectory, OpusVersion, "lib", $"libopus{Target.WasmOptimizationSuffix}{Target.WasmMemoryModeSuffix}.a"));
//		PublicAdditionalLibraries.Add(Path.Combine(LibRootDirectory, OpusVersion, "lib", $"libspeex_resampler{Target.WasmOptimizationSuffix}.a"));
	}
}
