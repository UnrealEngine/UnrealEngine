// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;
using System.IO;

public class UElibPNG_Wasm : UElibPNG
{
	protected override string LibPNGVersion { get { return "libPNG-1.5.27"; } }
	protected override string LibRootDirectory { get { return Target.WasmPlatform.PlatformThirdPartySourceDirectory; } }

	protected override string LibPNGPath { get { return Path.Combine(LibRootDirectory, "libPNG", LibPNGVersion, "lib"); } }

	public UElibPNG_Wasm(ReadOnlyTargetRules Target) : base(Target)
	{
		PublicAdditionalLibraries.Add(Path.Combine(LibPNGPath, "libpng" + Target.WasmOptimizationSuffix + Target.WasmMemoryModeSuffix + ".a"));
	}
}
