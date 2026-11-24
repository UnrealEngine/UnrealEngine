// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class WebTestsTarget_Wasm : WebTestsTarget
{
	public WebTestsTarget_Wasm(TargetInfo Target) : base(Target)
	{
		// The test runner runs in Node or a page through the global Module, and exits when main returns (as WasmRuntimeTest)
		WasmPlatform.bNodeSmoke = true;
		// Catch2 reports a failed REQUIRE with an exception; the objects are compiled with -fexceptions (bForceEnableExceptions),
		// and em++ needs it at link too, or a throw aborts the program
		WasmPlatform.ExtraLinkArgs = "-fexceptions";
	}
}
