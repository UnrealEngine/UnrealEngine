// Copyright Epic Games, Inc. All Rights Reserved.
// w161 (Docs/Plans/browser-port.md D8): no Oodle SDK for WebAssembly; a stub library that fails loudly on any call.

using System.IO;
using UnrealBuildTool;

public class OodleDataCompression_Wasm : OodleDataCompression
{
	string Arch => Target.Architecture == UnrealArch.Wasm64 ? "wasm64" : "wasm32";
	// UE 5.9 WEB-12: the real Oodle Data 2.9.16 built for wasm from the engine's own source zip (BuildThirdParty.py OodleData),
	// so Oodle-compressed cooked data decodes (ControlRig's rig hierarchy aborted every map load through the stub). The stub
	// stays the fallback for a kit without the library, and still fails loudly on every call.
	bool bRealOodle => File.Exists(Path.Combine(EngineDirectory, "Platforms", "Wasm", "Build", "ThirdParty", "OodleData", Arch, "libOodleData.a"));
	string LibName => bRealOodle ? "OodleData" : "OodleStub";
	protected override string LibDirectory => Path.Combine(EngineDirectory, "Platforms", "Wasm", "Build", "ThirdParty", LibName, Arch);
	protected override string ReleaseLibraryName => $"lib{LibName}.a";
	protected override string DebugLibraryName => $"lib{LibName}.a";

	public OodleDataCompression_Wasm(ReadOnlyTargetRules Target) : base(Target)
	{
	}
}
