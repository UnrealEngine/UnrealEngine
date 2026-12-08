// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;
using System.IO;

public class UEOgg_Wasm : UEOgg
{
	protected override string LibRootDirectory { get { return Target.WasmPlatform.PlatformThirdPartySourceDirectory; } }

	public UEOgg_Wasm(ReadOnlyTargetRules Target) : base(Target)
	{
		PublicAdditionalLibraries.Add(OggLibPath + "/libogg" + Target.WasmOptimizationSuffix + Target.WasmMemoryModeSuffix + ".a");
	}
}
