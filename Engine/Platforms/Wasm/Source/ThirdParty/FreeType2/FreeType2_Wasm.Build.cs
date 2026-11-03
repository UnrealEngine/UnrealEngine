// Copyright Epic Games, Inc. All Rights Reserved.
// w161 (Docs/Plans/browser-port.md P5.2): FreeType 2.14.1 (the engine's source), built by
// Engine/Platforms/Wasm/Build/BuildThirdParty.py FreeType2 without bzip2, PNG, HarfBuzz and Brotli.

using System.IO;
using UnrealBuildTool;

public class FreeType2_Wasm : FreeType2
{
	protected override string FreeType2Version { get { return "FreeType2-2.14.1"; } }

	public FreeType2_Wasm(ReadOnlyTargetRules Target) : base(Target)
	{
		string Arch = Target.Architecture == UnrealArch.Wasm64 ? "wasm64" : "wasm32";
		PublicAdditionalLibraries.Add(Path.Combine(EngineDirectory, "Platforms", "Wasm", "Build", "ThirdParty", "FreeType2", Arch, "libFreeType2.a"));
	}
}
