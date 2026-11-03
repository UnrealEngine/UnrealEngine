// Copyright Epic Games, Inc. All Rights Reserved.
// w161 (Docs/Plans/browser-port.md P5.2): libPNG 1.6.44 (the engine's source), built by
// Engine/Platforms/Wasm/Build/BuildThirdParty.py libPNG.

using System.IO;
using UnrealBuildTool;

public class UElibPNG_Wasm : UElibPNG
{
	public UElibPNG_Wasm(ReadOnlyTargetRules Target) : base(Target)
	{
		string Arch = Target.Architecture == UnrealArch.Wasm64 ? "wasm64" : "wasm32";
		PublicAdditionalLibraries.Add(Path.Combine(EngineDirectory, "Platforms", "Wasm", "Build", "ThirdParty", "libPNG", Arch, "liblibPNG.a"));
	}
}
