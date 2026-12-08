// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;
using System;
using System.IO;

public class BLAKE3_Wasm : BLAKE3
{
	public BLAKE3_Wasm(ReadOnlyTargetRules Target) : base(Target)
	{
		string ModulePath = GetModuleDirectoryForSubClass(GetType()).FullName;
		PublicAdditionalLibraries.Add(Path.Combine(ModulePath, Version, "lib", "Wasm64", "Release", "libBLAKE3" + Target.WasmMemoryModeSuffix + ".a"));
	}
}
