// Copyright Epic Games, Inc. All Rights Reserved.
// w161 (Docs/Plans/browser-port.md P1.3): zlib on Wasm is the Emscripten port (-sUSE_ZLIB=1), with the engine's 1.3 headers.

using UnrealBuildTool;

public class zlib_Wasm : zlib
{
	public zlib_Wasm(ReadOnlyTargetRules Target) : base(Target)
	{
		PublicSystemLibraries.Add("-sUSE_ZLIB=1");
	}
}
