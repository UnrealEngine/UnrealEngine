// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;
using System.IO;

public class HarfBuzz_Wasm : HarfBuzz
{
	protected override string HarfBuzzVersion => "harfbuzz-2.4.0";
	protected override string LibRootDirectory => PlatformModuleDirectory;
	protected override string LibHarfBuzzRootPath => Path.Combine(LibRootDirectory, HarfBuzzVersion, "lib");
	
	public HarfBuzz_Wasm(ReadOnlyTargetRules Target) : base(Target)
	{
		// Can't be used without our dependencies
		if (!Target.bCompileFreeType || !Target.bCompileICU)
		{
			return;
		}

		// base added 0 for unknown platform
		PublicDefinitions.Remove("WITH_HARFBUZZ=0");
		PublicDefinitions.Add("WITH_HARFBUZZ=1");

		// library to link
		PublicAdditionalLibraries.Add(Path.Combine(LibHarfBuzzRootPath, $"libharfbuzz{Target.WasmOptimizationSuffix}{Target.WasmMemoryModeSuffix}.a"));
	}
}
