// Copyright Epic Games, Inc. All Rights Reserved.
// w161 (Docs/Plans/browser-port.md P1.3): BLAKE3 1.3.1, portable C only, built by Engine/Platforms/Wasm/Build/BuildThirdParty.py.

using System.IO;
using UnrealBuildTool;

public class BLAKE3_Wasm : BLAKE3
{
	public BLAKE3_Wasm(ReadOnlyTargetRules Target) : base(Target)
	{
		string Arch = Target.Architecture == UnrealArch.Wasm64 ? "wasm64" : "wasm32";
		PublicAdditionalLibraries.Add(Path.Combine(EngineDirectory, "Platforms", "Wasm", "Build", "ThirdParty", "BLAKE3", Arch, "libBLAKE3.a"));
	}
}
