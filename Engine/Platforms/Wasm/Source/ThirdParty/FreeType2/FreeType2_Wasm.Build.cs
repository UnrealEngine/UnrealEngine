// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;
using System.IO;

public class FreeType2_Wasm : FreeType2
{
	protected override string FreeType2Version { get { return "FreeType2-2.10.0"; } }

	public FreeType2_Wasm(ReadOnlyTargetRules Target) : base(Target)
	{
		PublicAdditionalLibraries.Add(Path.Combine(FreeType2LibPath, $"libfreetype{Target.WasmOptimizationSuffix}{Target.WasmMemoryModeSuffix}.a"));
	}
}
