// Copyright Epic Games, Inc. All Rights Reserved.
// UE 5.9 WEB-16 (from the large-game web port f638a03): the OodleNetwork plugin is enabled by default, and its base rule throws on a platform that
// names no library ("Platform Wasm doesn't have OodleData libraries properly set up"), which stopped every stock Wasm game
// (UnrealGame, the templates) at the rules stage. There is no Oodle Network SDK for WebAssembly: this names the link-stub
// library Build/BuildThirdParty.py builds from Build/ThirdPartySource/OodleNetStub (each stub logs once and fails safely).

using System.IO;
using UnrealBuildTool;

public class OodleNetworkHandlerComponent_Wasm : OodleNetworkHandlerComponent
{
	string Arch => Target.Architecture == UnrealArch.Wasm64 ? "wasm64" : "wasm32";
	protected override string LibDirectory => Path.Combine(EngineDirectory, "Platforms", "Wasm", "Build", "ThirdParty", "OodleNetStub", Arch);
	protected override string ReleaseLibraryName => "libOodleNetStub.a";
	protected override string DebugLibraryName => "libOodleNetStub.a";

	public OodleNetworkHandlerComponent_Wasm(ReadOnlyTargetRules Target) : base(Target)
	{
	}
}
