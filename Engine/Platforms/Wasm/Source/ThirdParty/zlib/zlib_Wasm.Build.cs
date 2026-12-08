// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;
using System.IO;

public class zlib_Wasm : zlib
{
	public zlib_Wasm(ReadOnlyTargetRules Target) : base(Target)
	{
		string ModulePath = GetModuleDirectoryForSubClass(GetType()).FullName;
		PublicAdditionalLibraries.Add(Path.Combine(ModulePath, Version, "lib", "Wasm64", "Release", "libzlibstatic" + Target.WasmMemoryModeSuffix + ".a"));
	}
}
