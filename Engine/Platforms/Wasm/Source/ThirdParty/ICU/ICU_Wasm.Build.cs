// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;
using System.IO;

public class ICU_Wasm : ICU
{
	protected override string ICUVersion =>  ICU64VersionString;
	protected override string ICULibRootPath => GetModuleDirectoryForSubClass(GetType()).FullName;

	protected override string PlatformName => "";

	public ICU_Wasm(ReadOnlyTargetRules Target) : base(Target)
	{
		PublicAdditionalLibraries.Add(Path.Combine(ICULibPath, "libicu" + Target.WasmOptimizationSuffix + Target.WasmMemoryModeSuffix + ".a"));
	}
}
