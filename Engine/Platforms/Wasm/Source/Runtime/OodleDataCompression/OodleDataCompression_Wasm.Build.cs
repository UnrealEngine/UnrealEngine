// Copyright Epic Games, Inc. All Rights Reserved.
// Oodle Data for the web: the engine's Oodle Data SDK built for wasm32 and wasm64 (Build/BuildThirdParty.py OodleData).

using System.IO;
using UnrealBuildTool;

public class OodleDataCompression_Wasm : OodleDataCompression
{
	string Arch => Target.Architecture == UnrealArch.Wasm64 ? "wasm64" : "wasm32";
	// The real library (Oodle Data 2.9.16 from the engine's own source zip) when the kit has it, so Oodle-compressed cooked data
	// decodes; otherwise the stub library, which fails loudly on every call.
	bool bRealOodle => File.Exists(Path.Combine(EngineDirectory, "Platforms", "Wasm", "Build", "ThirdParty", "OodleData", Arch, "libOodleData.a"));
	string LibName => bRealOodle ? "OodleData" : "OodleStub";
	protected override string LibDirectory => Path.Combine(EngineDirectory, "Platforms", "Wasm", "Build", "ThirdParty", LibName, Arch);
	protected override string ReleaseLibraryName => $"lib{LibName}.a";
	protected override string DebugLibraryName => $"lib{LibName}.a";

	public OodleDataCompression_Wasm(ReadOnlyTargetRules Target) : base(Target)
	{
	}
}
